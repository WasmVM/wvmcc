#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include "TypeMap.hpp"
#include "SymbolTable.hpp"
#include "GlobalDataAllocator.hpp"
#include "../parser/AddressTakenAnalyzer.hpp"
#include "../parser/SetjmpSites.hpp"
#include "../common.hpp"
#include "../parser/AST.hpp"
#include "../parser/Semantic.hpp"
#include <WasmVM.hpp>
#include <vector>
#include <stack>
#include <unordered_map>
#include <unordered_set>

namespace wvmcc::codegen {

class ModuleCodegen; // forward declaration to break circular include

// Tracks break/continue targets for nested loops and switch statements.
// breakDepth/continueDepth store the value of currentBlockDepth_ *after* the
// corresponding scope (Block/Loop) has been opened. The Br index from any
// emission point inside is then `currentBlockDepth_ - savedDepth`.
struct ControlFlowEntry {
    enum Kind { Loop, Switch } kind;
    int breakDepth;
    int continueDepth;
    // #294: how many VLAs were live where `break` and `continue` land, so a
    // branch releases the ones declared since (FunctionCodegen::vlaLive_).
    size_t breakVla = 0;
    size_t continueVla = 0;
};

class FunctionCodegen {
public:
    FunctionCodegen(const TypeMap& typeMap, SymbolTable& symbolTable,
                    GlobalDataAllocator* dataAllocator = nullptr,
                    ModuleCodegen* moduleCg = nullptr,
                    const wvmcc::parser::Semantic* semantic = nullptr);

    // Generate code for a function definition
    WasmVM::WasmFunc generate(const wvmcc::parser::FunctionDefPtr& funcDef,
                              const wvmcc::parser::Semantic& semantic);

    // Allocate a local variable (returns Wasm local index or shadow-stack frame offset)
    // `minAlign` (#169): an object's declared `_Alignas`, when stricter than its
    // type's alignment; 0 otherwise.
    int allocLocal(const wvmcc::parser::TypeNodePtr& type, bool isAddressTaken = false,
                   size_t minAlign = 0);

    const wvmcc::parser::AddressTakenResult& getAddressTaken() const {
        return addressTaken_;
    }

    bool hasAddressTakenVariables() const {
        return !addressTaken_.empty();
    }

    const std::vector<WasmVM::WasmInstr>& getInstructions() const {
        return instrBuffer_;
    }

    const std::vector<wvmcc::Diagnostic>& getDiagnostics() const {
        return diagnostics_;
    }

    // M2-E: positions within `instrBuffer_` where a data-pointer i64.const
    // was emitted, paired with the mem[0] address pushed. ModuleCodegen
    // reads this after generate() to populate reloc.CODE.
    struct DataPtrSite {
        size_t instrIdx;
        size_t address;
    };
    const std::vector<DataPtrSite>& getDataPtrSites() const { return dataPtrSites_; }

    // #79: positions within `instrBuffer_` where a function-pointer value
    // (`i64.const (funcptr-tag | table-slot)`) was emitted, paired with the
    // referenced function name. The linker rebases the embedded slot when it
    // merges per-TU funcref tables into one unified table.
    struct FuncPtrSite {
        size_t instrIdx;
        std::string funcName;
    };
    const std::vector<FuncPtrSite>& getFuncPtrSites() const { return funcPtrSites_; }
    // optimizations#13: the shadow-stack frame, for the optimizer's mem[1]
    // declaration. Valid once generate() has run: whether a prologue was
    // emitted, the local holding the frame pointer (written once, by the
    // prologue), the frame's final size, and every object placed in it as
    // (offset, size) from the frame pointer.
    struct FrameObject { size_t offset; size_t size; };
    bool hasFrame() const { return frameEmitted_; }   // getFramePointerLocal(): below
    size_t getFrameSize() const { return frameSize_; }
    const std::vector<FrameObject>& getFrameObjects() const { return frameObjects_; }

    void emit(const WasmVM::WasmInstr& instr);

    // Emit `unreachable` AND record an error diagnostic for an unhandled or
    // erroneous construct (design Step 5.1: no silent wrong code).
    void emitUnimplemented(const std::string& message,
                           std::optional<wvmcc::SourceSpan> span = std::nullopt);

    // Push a GlobalMem's mem[0] address: a baked `i64.const` for a locally
    // defined object, or `global.get` of the imported address-global for a
    // cross-TU `extern` reference (resolved by the linker).
    void emitGlobalMemAddr(const GlobalMem& gm);

    // needLValue=true: leave the address (i64) on the stack rather than the value.
    void emitExpr(const wvmcc::parser::ExprPtr& expr, bool needLValue = false);

    // Whether evaluating `expr` for its value leaves exactly one result on the
    // stack (false for void/struct-returning calls and void va_* builtins).
    bool exprLeavesValue(const wvmcc::parser::ExprPtr& expr);

    // #174: whether `expr` has void type — a cast to void, a call returning
    // void, a ?: whose second and third operands are both void, or a comma
    // expression whose right operand is void.
    bool exprIsVoid(const wvmcc::parser::ExprPtr& expr);

    // C 6.5.1.1: pick the generic association whose type name is compatible with
    // the (lvalue-converted) controlling type, else the `default`. Returns the
    // selected expression, or null if nothing matches.
    wvmcc::parser::ExprPtr selectGenericAssociation(
        const wvmcc::parser::GenericSelectionExpr& g) const;

    void emitIntegerLiteral(const wvmcc::parser::IntegerLiteral& expr);
    void emitCharLiteral(const wvmcc::parser::CharLiteral& expr);
    void emitFloatLiteral(const wvmcc::parser::FloatLiteral& expr);
    void emitIdentifierExpr(const wvmcc::parser::IdentifierExpr& expr, bool needLValue = false);
    void emitBinaryExpr(const wvmcc::parser::BinaryExpr& expr, bool needLValue = false);
    void emitUnaryExpr(const wvmcc::parser::UnaryExpr& expr, bool needLValue = false);
    void emitPostfixUnaryExpr(const wvmcc::parser::PostfixUnaryExpr& expr, bool needLValue = false);
    void emitCastExpr(const wvmcc::parser::CastExpr& expr);
    // Rewrite an lvalue into an equivalent one whose address subexpression has
    // already been evaluated, exactly once, into a temporary pointer — so a
    // desugaring that names the operand more than once (`E = E + 1` for
    // `++`/`--`) cannot repeat its side effects or land its read and its write
    // on different objects (#124). Returns null for a bare identifier, which
    // needs no rewriting. On a non-null result the caller must
    // symbolTable_.popScope() when done with it.
    wvmcc::parser::ExprPtr materializeLValueOnce(const wvmcc::parser::ExprPtr& lvalue,
                                                 const wvmcc::SourceSpan& span);
    // 6.5.16.1p2: bring the value on top of the stack to the type of the
    // assignment expression — the Wasm-level conversion, `_Bool`'s 0/1
    // normalization, and a char/short's width truncation. Every assignment
    // path needs all three, and only the register-local path had them; the
    // memory-resident paths each got some subset, which is how #121's
    // validation failure and the unnarrowed assignment value arose. One
    // definition so they cannot drift apart again. `targetVt` is passed in
    // rather than derived so each caller keeps its own fallback for a null
    // `targetType`. `rhsUnsigned` is the signedness of the rhs's C type, which
    // selects zero-extension and the unsigned int->float conversion.
    void emitAssignmentConversion(const wvmcc::parser::TypeNodePtr& targetType,
                                  WasmVM::ValueType rhsVt,
                                  WasmVM::ValueType targetVt,
                                  bool rhsUnsigned);

    // Reduce the i32 value on top of the stack to the width of `targetType` when
    // it is a narrow integer type (char/short) — masking for unsigned, sign-
    // extending for signed. No-op for wider types, non-integers, or _Bool (whose
    // 0/1 normalization is handled separately). Used by both explicit casts and
    // assignment/initialization conversions (6.3.1.3 / 6.5.16.1).
    void emitIntegerNarrow(const wvmcc::parser::TypeNodePtr& targetType);
    void emitCallExpr(const wvmcc::parser::CallExpr& expr);
    void emitMemberAccessExpr(const wvmcc::parser::MemberExpr& expr, bool needLValue = false);
    void emitArrayIndexExpr(const wvmcc::parser::IndexExpr& expr, bool needLValue = false);

    // Where an lvalue lives, for choosing how to load/store it. An access
    // rooted at a named object resolves to a *static* memory (mem[0] for a
    // file-scope GlobalMem, mem[1] for a shadow-stack MemoryLocal) and uses a
    // plain load/store with an untagged frame/static address. An access rooted
    // at a pointer value (deref/arrow/pointer-index anywhere in the chain) is
    // Dynamic: the pointer carries its memidx in the high nibble (see the
    // tagged-pointer model below), so the load/store must dispatch on that tag.
    // Classifies where an lvalue lives. A *static* access targets a known
    // linear memory `memidx` (0 = file-scope mem[0], 1 = shadow-stack mem[1],
    // 2..14 = an __attribute__((wvmcc_memidx(N))) placement) and uses a plain
    // load/store with that index. A *Dynamic* access is rooted at an opaque
    // pointer value, so it dispatches on the pointer's high-nibble tag at the
    // access site. A *Claimed* access (#333) is rooted at a pointer to a
    // wvmcc_memspace(N) struct or union: the address is still a tagged pointer
    // value, but the memory is known to be `memidx`, so the access masks the
    // tag off and loads/stores memory N directly. The Mem0/Mem1/Dynamic
    // spellings are kept for readability; equality compares both kind and memidx.
    struct AddrKind {
        enum Kind : uint8_t { KStatic, KDynamic, KClaimed };
        Kind kind = KStatic;
        uint8_t memidx = 0;
        bool operator==(const AddrKind& o) const { return kind == o.kind && memidx == o.memidx; }
        bool operator!=(const AddrKind& o) const { return !(*this == o); }
        static AddrKind mem(uint8_t m) { return AddrKind{KStatic, m}; }
        static AddrKind claimed(uint8_t m) { return AddrKind{KClaimed, m}; }
        static const AddrKind Mem0;
        static const AddrKind Mem1;
        static const AddrKind Dynamic;
    };
    AddrKind addressKind(const wvmcc::parser::Expr* e);
    // #333: the memory a pointer of type `ptrType` is claimed to point into
    // (its pointee's wvmcc_memspace), or nullopt when it has none.
    std::optional<uint8_t> claimedMemspace(const wvmcc::parser::TypeNodePtr& ptrType) const;
    // #333: [address] -> loaded value / [address, value] -> (), for an access
    // of kind `k`: tag dispatch, a claimed memory, or a static memory.
    void emitAccessLoad(AddrKind k, const wvmcc::parser::TypeNodePtr& type);
    void emitAccessStore(AddrKind k, const wvmcc::parser::TypeNodePtr& type);
    // #333: [tagged address] -> [address in memory m], trapping first under
    // --check-memory-claims when the tag is not m.
    void emitClaimedAddress(uint8_t m);
    // Highest live memidx (from ModuleCodegen, or 1 when standalone): sizes the
    // runtime tag dispatch in emitTaggedLoad/Store.
    uint8_t maxMemidx() const;
    // Trap when the i32 nibble in `nibbleLocal` is above maxMemidx() (#153).
    void emitTrapAboveMemidxBound(int nibbleLocal);

    // Tagged-pointer model (memidx in bits [60:63], offset in [0:59]):
    //   &x / array-or-aggregate decay produce a pointer *value* whose high
    //   nibble is the object's memidx (mem[1] locals -> 1, mem[0] globals/heap
    //   -> 0). Frame/static addresses used for direct named access stay
    //   untagged. A deref through an opaque pointer dispatches on the nibble.
    static constexpr int    kMemidxShift = 60;
    // #298: the shadow stack's limit, 2^60, the first offset a tagged pointer
    // cannot name. A VLA larger than this traps, and __wvmcc_stack_grow never
    // lets SP pass it (startwrapper::kStackLimit mirrors it).
    static constexpr uint64_t kStackLimit = (uint64_t)1 << kMemidxShift;
    static constexpr int64_t kPtrTagMask = (int64_t)0xF << 60;
    static constexpr int64_t kPtrOffMask = ~((int64_t)0xF << 60);
    // #79: a function pointer is a tagged i64 whose high nibble is this
    // sentinel (distinct from mem[0]=0 / mem[1]=1, so NULL=0 is never a valid
    // function pointer) and whose low bits hold a funcref-table slot, called via
    // call_indirect. Memory-storable, unlike a Wasm funcref.
    static constexpr int64_t kFuncPtrTag = (int64_t)0xF << 60;
    // Emit a function-pointer value for `name`: `i64.const (kFuncPtrTag | slot)`,
    // interning a funcref-table slot and recording a relocation site.
    void emitFuncPtrValue(const std::string& name);
    // OR the memidx tag (mem[1] only; mem[0]/Dynamic are no-ops) onto the i64
    // address currently on the operand stack.
    void emitApplyTag(AddrKind k);
    // #135: a struct or union argument is passed by value (6.5.2.2p4), so the
    // caller copies it into its own frame and hands over the copy's address.
    // Leaves that address, tagged mem[1], on the stack. Without the copy the
    // callee would be writing into the caller's object.
    void emitAggregateArgument(const wvmcc::parser::ExprPtr& arg,
                               const wvmcc::parser::TypeNodePtr& type);
    // True when this expression's type is a struct or union, i.e. an argument
    // that travels by address and needs the copy above.
    bool isStructOrUnionExpr(const wvmcc::parser::ExprPtr& e);
    // #341: the address of a Dynamic access, kept as the pointer value it is
    // rooted at plus a byte offset from it. The tag is read from `root` alone,
    // so every access through the same pointer tests the same value, and the
    // address is (root & kPtrOffMask) + offLocal + off. `root` and `offLocal`
    // are i64 locals (offLocal -1 when the offset is the constant `off` only).
    struct DynAddr {
        int root = -1;
        int offLocal = -1;
        int64_t off = 0;
    };
    // Leave nothing on the stack; return the (root, offset) of a pointer value
    // `e` (`p`, `p + i`, `p - i`; anything else is its own root at offset 0).
    DynAddr emitPointerRoot(const wvmcc::parser::ExprPtr& e);
    // Same for a Dynamic lvalue `e` (`p->m`, `p[i]`, `*p`, `.m` / `[i]` of one
    // of those; anything else is its own root at offset 0).
    DynAddr emitDynamicAddress(const wvmcc::parser::ExprPtr& e);
    // The same for an expression known to be `.m`/`->m`, `[i]` or unary `*`.
    DynAddr dynAddressOf(const wvmcc::parser::Expr& e);
    // Add the i64 on top of the stack to `a`'s offset.
    void addDynOffset(DynAddr& a, bool subtract = false);
    // Push root + offset: the pointer value the address denotes.
    void pushDynPointer(const DynAddr& a);
    // Push (root & kPtrOffMask) + offset: the address inside its memory.
    void pushDynMasked(const DynAddr& a);
    // Load / store `type` through `a`, dispatching on root's tag. The store
    // takes its value from `valLocal`.
    void emitDynLoad(const DynAddr& a, const wvmcc::parser::TypeNodePtr& type);
    void emitDynStore(const DynAddr& a, const wvmcc::parser::TypeNodePtr& type, int valLocal);
    // Run `arm(m)` under a test of root's tag for each memory m, with the masked
    // address in `maskedLocal`. A tag above maxMemidx() traps in the last else,
    // so the tag computation itself stays free of traps.
    void emitDynDispatch(const DynAddr& a, int maskedLocal, WasmVM::index_t* resultBlock,
                         const std::function<void(uint8_t)>& arm);
    // materializeLValueOnce's synthetic pointers for Dynamic lvalues: the name
    // maps to the cached (root, offset), so the rebuilt access keeps its root.
    std::unordered_map<std::string, DynAddr> splitPointers_;
    // #341: one side of an aggregate copy. A Dynamic side is a (root, offset);
    // any other side is an address held in `local`.
    struct CopySide {
        AddrKind k;
        int local = -1;
        DynAddr dyn;
    };
    // Evaluate the address of aggregate lvalue `e` as a copy side.
    CopySide emitCopySide(const wvmcc::parser::ExprPtr& e);
    // Copy an aggregate of `size` bytes between two sides. A static side's
    // memory is its memidx and its address is raw; a Dynamic side's memory is
    // only known at run time, so the copy dispatches on its root's tag (#139).
    // Either side, or both, may be Dynamic.
    void emitAggregateCopy(CopySide dst, CopySide src, size_t size);
    // Push the side's address as a pointer value (tagged for mem[1..]).
    void pushCopySidePointer(const CopySide& s);
    // Assuming a tagged i64 pointer is on the stack, emit a load of `type`
    // that masks off the tag and dispatches to mem[0] or mem[1] by the nibble.
    void emitTaggedLoad(const wvmcc::parser::TypeNodePtr& type);
    // Assuming [tagged-addr(i64), value(T)] are on the stack (addr pushed
    // first), emit a tag-dispatched store of `type`.
    void emitTaggedStore(const wvmcc::parser::TypeNodePtr& type);

    // #79: whether an indirect call through `callee` leaves a value on the
    // stack (false for a void-returning function pointer).
    bool indirectCallLeavesValue(const wvmcc::parser::ExprPtr& callee);

    void emitCompoundLiteralExpr(const wvmcc::parser::CompoundLiteral& expr, bool needLValue = false);

    // Copy `size` bytes from the address in `srcAddrLocal` (memory `srcMemidx`)
    // to the address in `dstAddrLocal` (memory `dstMemidx`), in 8/4/2/1-byte
    // chunks. Used for aggregate copy-initialization (`struct q = <rvalue>;`).
    void emitBytewiseCopy(int dstAddrLocal, uint8_t dstMemidx,
                          int srcAddrLocal, uint8_t srcMemidx, size_t size);
    // #223: store zero over `size` bytes at the address in `addrLocal`
    // (memory `memidx`), in 8/4/2/1-byte chunks as emitBytewiseCopy copies.
    // An automatic aggregate with an initializer list is zeroed first, so the
    // subobjects the list leaves out are zero (6.7.9p21).
    void emitZeroFill(int addrLocal, uint8_t memidx, size_t size);

    void emitStmt(const wvmcc::parser::StmtPtr& stmt);
    void emitBlockItem(const wvmcc::parser::BlockItemPtr& item);

    // Emit a sequence of block items at one lexical level, lifting forward
    // gotos at this level into wrapping Blocks. Used by both function-body
    // emission and nested compound-statement emission.
    void emitItemsWithGotoLift(const std::vector<wvmcc::parser::BlockItemPtr>& items);

    // Whether `items` contain a label reached by a backward or non-local goto —
    // i.e. one the simple forward-goto lift cannot express. Such a block is
    // lowered via emitGotoDispatch (a state-machine dispatch loop) instead.
    bool topLevelNeedsGotoDispatch(const std::vector<wvmcc::parser::BlockItemPtr>& items);

    // Lower an arbitrary-goto block to a dispatch loop: split the items into
    // segments at labels, drive them by an i32 `state` local, and turn every
    // `goto L` into `state = seg(L); br $dispatch` and each label boundary into
    // a br_table dispatch target (WebAssembly has only structured control flow).
    void emitGotoDispatch(const std::vector<wvmcc::parser::BlockItemPtr>& items);

    // --- General-goto machinery (6.8.6.1, #109) ------------------------------
    // Every label gets a function-unique id (source order, 1-based), and one
    // shared i32 local (`gotoTargetLocal_`) holds the id of a pending goto
    // target (0 = normal sequential flow). Every dispatch loop keys its
    // br_table on that pending id, so a `goto` lowers uniformly to
    // "set target; br to the innermost dispatch loop whose block subtree owns
    // the label", and the target propagates *into* nested scopes: a routed
    // segment re-enters the construct that contains the label, each construct
    // on the path skips its condition/initializer while a target is pending
    // (see emitIf/While/ForStmt), and the label itself consumes the target
    // (emitLabelStmt). Entry-target labels are those some goto reaches by
    // entering a nested scope partway — the ones that need this descent.
    struct GotoDispatchCtx {
        int loopDepth;     // currentBlockDepth_ at the dispatch loop
        int exitDepth;     // currentBlockDepth_ at the enclosing exit block
        std::unordered_map<std::string, int> labelSeg; // top-level label -> segment
        std::unordered_set<std::string> subtreeEntry;  // entry-targets under any item
    };
    std::vector<GotoDispatchCtx> gotoDispatchStack_;

    std::unordered_map<std::string, int> labelId_;  // label -> function-unique id
    int maxLabelId_ = 0;
    std::unordered_set<std::string> entryTargets_;  // labels needing inward routing
    int gotoTargetLocal_ = -1;                      // shared pending-target local

    // Pre-body analysis (generate()): assign label ids in source order and
    // compute entryTargets_ from every goto/label pair's block relationship.
    void analyzeGotoLabels(const std::vector<wvmcc::parser::BlockItemPtr>& body);
    int idOf(const std::string& label);             // assigns lazily if unseen
    int ensureGotoTargetLocal();
    // Entry-target label names contained anywhere in a statement subtree.
    std::vector<std::string> entryTargetNamesIn(const wvmcc::parser::StmtPtr& s);
    // Emit an i32 that is nonzero iff the pending target equals one of `names`.
    void emitPendingTargetInSet(const std::vector<std::string>& names);

    // #167: a case/default label nested inside a statement of its switch body
    // (Duff's device, a label in an inner block, if or loop body) is reached
    // like an entry-target label: the switch sets the pending target to the
    // label's id and branches to the segment holding the enclosing statement;
    // the 6.8.6.1 descent guards then carry it inward. Each such label gets a
    // synthetic name (not a valid identifier) registered in entryTargets_.
    std::unordered_map<const wvmcc::parser::Stmt*, std::string> nestedCaseLabel_;
    int nestedCaseCount_ = 0;

    // All label names in the current function (function scope, 6.2.1), used by
    // emitGotoStmt's fallback diagnostic.
    std::unordered_set<std::string> functionLabels_;

    // For testing: force the frame-pointer local to a specific index.
    // In production, generate() sets this automatically when address-taken vars exist.
    void forceFramePointerLocal(int idx) { framePointerLocal_ = idx; }
    int getFramePointerLocal() const { return framePointerLocal_; }
    // #339: the name-section names of this function's locals (parameters
    // included), by local index: each parameter and each C variable held in a
    // wasm local by its C name, the frame pointer as `$fp`. Other locals the
    // compiler makes have none.
    const std::map<WasmVM::index_t, std::string>& getLocalNames() const { return localNames_; }

private:
    const TypeMap& typeMap_;
    SymbolTable& symbolTable_;
    GlobalDataAllocator* dataAllocator_;
    ModuleCodegen* moduleCg_;
    const wvmcc::parser::Semantic* semantic_;

    std::vector<WasmVM::WasmInstr> instrBuffer_;
    std::vector<WasmVM::ValueType> localTypes_;

    int localIndexCounter_ = 0;
    std::stack<ControlFlowEntry> controlFlowStack_;
    int currentBlockDepth_ = 0;            // # currently open block/loop/if scopes
    std::vector<wvmcc::Diagnostic> diagnostics_;
    int framePointerLocal_ = -1;
    std::map<WasmVM::index_t, std::string> localNames_;   // #339
    size_t frameSize_ = 0;
    bool frameEmitted_ = false;                 // #13: a prologue was emitted
    std::vector<FrameObject> frameObjects_;     // #13: see getFrameObjects()
    // #169: when non-zero, the frame holds an object whose alignment comes from
    // `_Alignas` (declared on it, or on a member of its type), and the prologue
    // aligns the frame pointer to this value. Frames of functions without such
    // objects are laid out exactly as before.
    size_t frameRealign_ = 0;
    int savedSpLocal_ = -1;   // the caller's SP, restored by the epilogue when realigned
    int frameEndLocal_ = -1;  // #300: fp + frameSize, set by the prologue (longjmp resumes to it)
    // #300: the inline mem[1] reserve check before SP moves to `endLocal`.
    void appendStackReserve(std::vector<WasmVM::WasmInstr>& out, int endLocal);
    void emitStackReserve(int endLocal);
    // #169: record a frame object's alignment; alignments above the largest
    // fundamental alignment (8) only arise from _Alignas.
    void noteFrameAlignment(size_t align) {
        if (align > kMaxFundamentalAlign && align > frameRealign_) frameRealign_ = align;
    }
    static constexpr size_t kMaxFundamentalAlign = 8;
    // #294: block-scope variable length arrays. Each lives on the shadow stack
    // above the frame (#300); the SP saved just before its declaration is restored
    // when execution leaves its scope (6.2.4p7 and footnote 35). vlaLive_ is
    // the VLAs in scope at the emission point, in declaration order;
    // vlaAtLabel_ the ones in scope at each label, for a goto.
    struct VlaScope { const wvmcc::parser::Declaration* decl; int saveLocal; };
    std::vector<VlaScope> vlaLive_;
    std::unordered_map<std::string, std::vector<const wvmcc::parser::Declaration*>> vlaAtLabel_;
    bool hasVla_ = false;   // a VLA was declared: the function gets a frame
    bool declaresVla_ = false;   // the pre-pass found a VLA declaration (#298)
    // Fills vlaAtLabel_, and rejects a goto or a switch's case/default label
    // that enters a VLA's scope (#297).
    void analyzeVlaScopes(const std::vector<wvmcc::parser::BlockItemPtr>& body);
    void emitVlaDeclaration(const wvmcc::parser::DeclarationPtr& v, const std::string& name,
                            const wvmcc::parser::TypeNodePtr& typeNode);
    // Evaluates a VLA bound into a new i64 local, trapping when it is not
    // greater than zero (6.7.6.2p5); returns the local.
    int emitVlaCount(const wvmcc::parser::ExprPtr& bound);
    // #295: run-time sizes. Each non-constant array bound is evaluated once,
    // where its declaration or type name is reached (6.8p3), into an i64 local
    // holding that layer's element count; vlaCounts_ maps the bound's node to
    // it. A typedef resolved again shares the node, so it shares the count.
    std::unordered_map<const wvmcc::parser::Expr*, int> vlaCounts_;
    // Evaluates every non-constant bound of `t` not evaluated yet, outermost
    // first (in source order), through emitVlaCount.
    void emitVlaBounds(const wvmcc::parser::TypeNodePtr& t);
    // #295 D13: traps (unreachable) when the size of a variable length array
    // type within `t` exceeds 2^60 bytes (kStackLimit). Each multiply is
    // checked before it is done, inner layer first. With `pushTop`, `t` is a
    // VLA type and its byte size is left on the stack.
    void emitVlaSizeChecks(const wvmcc::parser::TypeNodePtr& t, bool pushTop);
    void emitVlaArrayBytes(const wvmcc::parser::TypeNodePtr& arr, bool push);
    // Pushes the byte size of `t` as an i64: an i64.const unless `t` is a
    // VLA type, whose size is read from its evaluated counts.
    void emitTypeSize(const wvmcc::parser::TypeNodePtr& t);
    // The one place a VLA is allocated (#300): base = SP aligned up to `align`
    // when that exceeds 8, SP = base + bytes (a multiple of 8) once mem[1]
    // reaches it; returns the local holding the untagged base address.
    int emitVlaAlloc(int bytesLocal, size_t align);
    // Restores SP to its value before the VLA at index `depth` of vlaLive_, if
    // that VLA is live (a branch or a block end leaving it).
    void emitVlaRestoreTo(size_t depth);
    // #155: where each `return` sits in instrBuffer_. The frame keeps growing
    // after a return is emitted, so its epilogue is inserted once the final
    // frame size is known.
    std::vector<size_t> returnSites_;

    // ABI: hidden first parameter for struct-returning functions (-1 if not struct return)
    int hiddenRetPtrLocal_ = -1;
    // ABI: hidden trailing parameter for variadic callees (spill-base ptr, -1 if not variadic)
    int vaArgsPtrLocal_ = -1;
    // C return type when function returns a struct (used by emitReturnStmt)
    wvmcc::parser::TypeNodePtr returnTypeNode_;
    // Wasm result type so emitReturnStmt can coerce e.g. an `int` value
    // to i64 when the function signature says ssize_t/long. Unset for
    // void-returning functions (no return value to coerce).
    std::optional<WasmVM::ValueType> returnWasmType_;
    // C scalar return type node, so emitReturnStmt can apply the conversion-as-
    // by-assignment to the return value (narrowing to char/short width, _Bool
    // normalization). Null for struct/void returns.
    wvmcc::parser::TypeNodePtr returnScalarType_;
    // Name of the function currently being generated, for the __func__
    // predefined identifier (C 6.4.2.2).
    std::string currentFunctionName_;

    // Which objects in this function need a mem[1] slot. Keyed by the AST node
    // that declares each one, so sibling blocks that reuse a name are told
    // apart (#122); `unresolvedNames` is the by-name floor for anything the
    // analyzer could not resolve.
    wvmcc::parser::AddressTakenResult addressTaken_;

    // True when `decl` (or a parameter named `name` at list index `idx`) must
    // live in the frame rather than in a Wasm local.
    bool isAddressTakenDecl(const wvmcc::parser::Declaration* decl,
                            const std::string& name) const {
        return addressTaken_.decls.count(decl) > 0
            || addressTaken_.unresolvedNames.count(name) > 0;
    }
    bool isAddressTakenParam(std::size_t idx, const std::string& name) const {
        return addressTaken_.params.count(idx) > 0
            || addressTaken_.unresolvedNames.count(name) > 0;
    }

    // Sites where a data-pointer i64.const was emitted (M2-E).
    std::vector<DataPtrSite> dataPtrSites_;
    std::vector<FuncPtrSite> funcPtrSites_;

    int allocRawLocal(WasmVM::ValueType valType);
    std::vector<WasmVM::WasmInstr> generatePrologue();
    std::vector<WasmVM::WasmInstr> generateEpilogue();

    void emitStringLiteral(const wvmcc::parser::StringLiteral& expr);
    void emitStructCopyToHiddenPtr(const wvmcc::parser::ExprPtr& srcExpr);

    // --- #133: setjmp / longjmp ---------------------------------------------
    // The synthetic label naming each setjmp site, in source order; a site's id
    // is its index here. Empty when this function calls no setjmp, and then
    // none of the machinery below is emitted.
    wvmcc::parser::setjmpsites::Sites setjmpSites_;
    // setjmp's value for the site about to run: 0 on the original call, the
    // longjmp value on a resume. Paired with a flag, because resuming re-enters
    // the statement and so re-evaluates the setjmp call itself — the flag is
    // how that call tells the two apart.
    int setjmpRetLocal_ = -1;
    int setjmpResumedLocal_ = -1;
    // Scratch for the catch handler: the caught jmp_buf address and exception.
    int setjmpBufLocal_ = -1;
    int setjmpExnLocal_ = -1;
    // #298: SP at each site's call, by site index; empty unless the function
    // also declares a VLA.
    std::vector<int> setjmpSpLocals_;


    bool usesSetjmp() const { return !setjmpSites_.labels.empty(); }
    // Allocate the locals and the frame slot the machinery needs. Called once,
    // before the body is walked.
    void prepareSetjmp();
    // #199: push whether a longjmp is resuming at this very statement.
    void emitResumingHere();
    // __builtin_setjmp(env): arm `env` and yield this site's value.
    void emitSetjmpBuiltin(const wvmcc::parser::CallExpr& expr);
    // The catch handler that sits at the foot of the goto-dispatch loop.
    void emitLongjmpHandler(int dispatchLoopDepth);
    // A `long` type node — i64, the element type of a jmp_buf.
    wvmcc::parser::TypeNodePtr makeLongTypeNode() const;

    // #133: __builtin_wvmcc_longjmp(env, val) — emits `throw` of the longjmp
    // tag, and makes this TU the tag's owner. libc's setjmp.c only.
    void emitLongjmpThrow(const wvmcc::parser::CallExpr& expr);

    // __builtin_va_start / __builtin_va_arg / __builtin_va_end / __builtin_va_copy
    void emitVaBuiltin(const std::string& name, const wvmcc::parser::CallExpr& expr);

public:
    // #162: `long __builtin_wvmcc_memory_size(N)` and
    // `long __builtin_wvmcc_memory_grow(N, unsigned long delta)` lower to
    // memory.size / memory.grow on linear memory N, which must be an integer
    // constant expression in 0..14 (it is the instruction's immediate). Both
    // count 64 KiB pages; grow returns the old size, or -1 when the memory
    // cannot grow that far. mem[1] is the shadow stack, which only the
    // compiler grows (#300), so user code can measure it but not grow it.
    static constexpr const char* kMemorySizeBuiltin = "__builtin_wvmcc_memory_size";
    static constexpr const char* kMemoryGrowBuiltin = "__builtin_wvmcc_memory_grow";
    static bool isMemoryBuiltin(const std::string& name) {
        return name == kMemorySizeBuiltin || name == kMemoryGrowBuiltin;
    }

private:
    void emitMemoryBuiltin(const std::string& name, const wvmcc::parser::CallExpr& expr);

    // Emit a (possibly designated) initializer-list assigning into the storage
    // at `baseAddrLocal + 0`. memidx selects mem[0] (static / heap) vs mem[1]
    // (shadow stack).
    void emitListInitializer(int baseAddrLocal,
                             const wvmcc::parser::TypeNodePtr& type,
                             const wvmcc::parser::InitializerPtr& init,
                             uint8_t memidx);

    void emitReturnStmt(const wvmcc::parser::ReturnStmt& stmt);
    void emitExprStmt(const wvmcc::parser::ExprStmt& stmt);
    void emitCompoundStmt(const wvmcc::parser::CompoundStmt& stmt);
    // Emit a controlling expression as a valid i32 condition (reduces i64/f32/f64).
    void emitConditionI32(const wvmcc::parser::ExprPtr& cond);
    void emitIfStmt(const wvmcc::parser::IfStmt& stmt);
    void emitWhileStmt(const wvmcc::parser::WhileStmt& stmt);
    void emitForStmt(const wvmcc::parser::ForStmt& stmt);
    void emitDoWhileStmt(const wvmcc::parser::DoWhileStmt& stmt);
    void emitSwitchStmt(const wvmcc::parser::SwitchStmt& stmt);
    void emitBreakStmt(const wvmcc::parser::BreakStmt& stmt);
    void emitContinueStmt(const wvmcc::parser::ContinueStmt& stmt);
    void emitGotoStmt(const wvmcc::parser::GotoStmt& stmt);
    void emitLabelStmt(const wvmcc::parser::LabelStmt& stmt);

    // Control-flow helpers: push/pop ControlFlowEntry as scopes are opened.
    // pushLoop() takes explicit absolute depths for break / continue targets
    // (the value of currentBlockDepth_ right after the corresponding Block /
    // Loop was opened). pushSwitch() expects the outer break-target Block
    // has already been emitted.
    void pushLoop(int breakDepthAtOpen, int continueDepthAtOpen);
    void pushSwitch();
    void popControlFlow();
    // Br index for break/continue from the current emission point. continue
    // skips Switch entries to find the nearest enclosing loop.
    WasmVM::index_t breakDepth() const;
    WasmVM::index_t continueDepth() const;

    WasmVM::ValueType getExprType(const wvmcc::parser::ExprPtr& expr) const;

    // Return the C TypeNode for an expression (best-effort; may return nullptr).
    wvmcc::parser::TypeNodePtr getExprTypeNode(const wvmcc::parser::ExprPtr& expr) const;

    // The function type a call through a pointer goes through, with
    // typedef-names in its parameter types resolved; nullptr when the callee
    // is not a function or a pointer to one.
    wvmcc::parser::TypeNodePtr indirectCalleeType(const wvmcc::parser::ExprPtr& callee) const;

    // #325: true when `expr` names an int-typed bit-field narrower than int,
    // which the integer promotions turn into `int` (6.3.1.1p2) although its
    // declared type may be `unsigned int`.
    bool isIntPromotedBitfield(const wvmcc::parser::ExprPtr& expr) const;
};

} // namespace wvmcc::codegen
