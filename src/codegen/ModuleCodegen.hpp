#pragma once

#include <cstdint>
#include "TypeMap.hpp"
#include "SymbolTable.hpp"
#include "TypeIndexCache.hpp"
#include "GlobalDataAllocator.hpp"
#include "FunctionCodegen.hpp"
#include "../parser/AST.hpp"
#include "../parser/Semantic.hpp"
#include "../link/SignatureRecord.hpp"
#include <WasmVM.hpp>
#include <vector>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <utility>

namespace wvmcc::codegen {

// Compile mode controls how each TU is emitted. Freestanding produces a
// self-contained module (M1-style: own memories, own stack pointer, start
// wrapper around main calling sys_proc.exit). Linkable (M2-D) produces an
// object suitable for the integrated linker — imports `env.__*` runtime
// state and emits no start wrapper.
enum class CompileMode {
    Freestanding,
    Linkable,
};

class ModuleCodegen {
public:
    ModuleCodegen(const wvmcc::parser::Semantic& semantic);

    // Set the compile mode. Default is Freestanding (M2-F-era; M2-D flips
    // this to Linkable by default).
    void setCompileMode(CompileMode mode) { compileMode_ = mode; }
    CompileMode getCompileMode() const { return compileMode_; }

    // Supply the parser's resolved enum-constant values so FunctionCodegen can
    // resolve an enum constant used in a runtime expression (the parser folds
    // them only at file scope / in constant expressions, leaving in-body uses
    // for scope-aware resolution here — after symbol lookup fails, a local can
    // no longer be shadowing the name). See Parser::getEnumConstants.
    void setEnumConstants(const std::unordered_map<std::string, long long>& m) { enumConstants_ = m; }

    // #162: `--max-memory=N:PAGES`. Freestanding only — a self-contained module
    // declares its own memories, so their maximum is set here; a linked
    // module's memories are made by the linker's crt0, which takes the same
    // option. Keyed by memory index, in 64 KiB pages.
    void setMemoryMaxPages(const std::map<uint32_t, uint64_t>& m) { memoryMaxPages_ = m; }

    // #333: `--check-memory-claims`. An access through a pointer to a
    // wvmcc_memspace(N) struct first traps if the pointer's tag is not N.
    void setCheckMemoryClaims(bool on) { checkMemoryClaims_ = on; }
    bool checkMemoryClaims() const { return checkMemoryClaims_; }

    // Generate a Wasm module from a translation unit
    WasmVM::WasmModule generate(const wvmcc::parser::TranslationUnitPtr& tu);

    // Public hooks used by FunctionCodegen during body emission.
    // Resolve an enumeration constant by name to its int value, or nullopt.
    std::optional<long long> lookupEnumConstant(const std::string& name) const {
        auto it = enumConstants_.find(name);
        if (it == enumConstants_.end()) return std::nullopt;
        return it->second;
    }
    // #79: assign (or fetch) the funcref-table slot for `name`, called lazily
    // when a function-pointer value is emitted during body generation. After
    // secondPass, emitFuncTable() materializes a funcref table + element
    // segment covering every interned slot.
    size_t internFuncTableSlot(const std::string& name);
    // typeIdx in module_.types for a function by name (looked up via FuncSymbol).
    std::optional<WasmVM::index_t> getFuncTypeIdx(const std::string& name) const;
    // Append a new mutable i32 global initialized to 0; return its index.
    // `name` is its name-section name (#339): `<function>.<variable>.guard`.
    WasmVM::index_t allocateGuardGlobal(const std::string& name);
    // Allocate space in mem[0] for a static local; return its address.
    size_t allocateStaticStorage(size_t size, size_t align);
    // Emit a block-scope static's constant initializer as an active data
    // segment at `addr` (mem `memidx`), exactly like a file-scope object — so
    // the object participates in the linker's data-extent tracking and rebasing
    // (a runtime store-loop init does not, and breaks across TUs). Returns true
    // if a segment was emitted or the init is all-zero (no segment needed);
    // false if the initializer is not a compile-time constant we can encode, in
    // which case the caller should fall back to a runtime store init.
    // `name` is the object's C name, the segment's name-section name (#339).
    bool emitStaticInitSegment(size_t addr, size_t size, uint8_t memidx,
                               const wvmcc::parser::TypeNodePtr& type,
                               const wvmcc::parser::InitializerPtr& init,
                               const std::string& name);
    // Intern a function type into module_.types (deduplicates).
    WasmVM::index_t internFuncType(const WasmVM::FuncType& ft);

    // The linker-visible name of the longjmp tag (#133).
    static constexpr const char* kLongjmpTagName = "__wvmcc_longjmp";

    // --- #133: the longjmp tag -----------------------------------------------
    // setjmp/longjmp is carried by one Wasm exception tag, `env.__wvmcc_longjmp`,
    // whose payload is (jmp_buf address as i64, value as i32). libc's setjmp.c
    // owns it: that TU throws through __builtin_wvmcc_longjmp and so defines and
    // exports the tag, while every TU that calls setjmp imports it to catch.
    // Both return the tag index, creating it on first use.
    //
    // A TU never needs both: only libc throws the builtin, and libc's setjmp.c
    // calls no setjmp. wantsLongjmpTagDefined() records which way the tag went
    // so a TU that somehow wants both can be diagnosed rather than emit a tag it
    // imports and throws.
    WasmVM::index_t longjmpTagForThrow();
    WasmVM::index_t longjmpTagForCatch();
    bool longjmpTagIsDefined() const { return longjmpTagDefined_; }
    bool hasLongjmpTag() const { return longjmpTagIdx_ >= 0; }

    // Highest linear-memory index in use by this module (>= 1: mem[0] heap +
    // mem[1] shadow stack always exist). Grows when a file-scope object is
    // placed via __attribute__((wvmcc_memidx(N))). FunctionCodegen reads this
    // to size the runtime tag-dispatch in emitTaggedLoad/Store.
    uint8_t maxDataMemidx() const { return maxDataMemidx_; }

    // #300: the function index FunctionCodegen calls to grow mem[1] (the
    // shadow stack) when SP would pass its end: `env.__wvmcc_stack_grow`, an
    // import the linker satisfies, in a linkable TU; a function of this module
    // in a freestanding one.
    WasmVM::index_t stackGrowFuncIndex() const { return (WasmVM::index_t)stackGrowFuncIdx_; }

    // M2-E: a module-level data-pointer relocation. `codeFuncIdx` is the
    // function's index within `module.funcs` (NOT the module-wide function
    // index space, which would include imports). `instrIdx` is the
    // instruction's position within that function's body. `dataSymbolIdx`
    // indexes `getDataSymbols()`.
    struct Relocation {
        size_t codeFuncIdx;
        size_t instrIdx;
        size_t dataSymbolIdx;
        int64_t addend;
    };
    struct DataSymbol {
        std::string name;
        size_t address; // mem[0] offset of the referenced datum
    };
    // optimizations#13: each defined function's shadow-stack frames, by
    // defined-function index, for the optimizer's mem[1] declaration
    // (ObjectOptimizer.hpp). Only functions that emitted a prologue appear;
    // codegen gives each one frame. wvmcc#344: after optimization a function
    // may have several (one per body inline copied into it).
    struct FrameInfo {
        uint32_t framePointerLocal;
        uint64_t frameSize;
        std::vector<std::pair<uint64_t, uint64_t>> objects; // (offset, size) from fp
    };
    const std::map<size_t, std::vector<FrameInfo>>& getFrames() const { return frames_; }
    // wvmcc#344: after the object is optimized, the frames as the optimizer
    // returned them (Result::memories), so the object carries frames that fit
    // the optimized module (ObjectOptimizer.cpp).
    void replaceFrames(std::map<size_t, std::vector<FrameInfo>> frames) { frames_ = std::move(frames); }
    // The global holding __stack_pointer (imported or defined), or -1.
    int getStackPointerGlobal() const { return stackPtrGlobalIdx_; }

    const std::vector<Relocation>& getRelocations() const { return relocations_; }
    const std::vector<DataSymbol>& getDataSymbols() const { return dataSymbols_; }

    // #79: a function-pointer relocation site — an `i64.const (tag | slot)`
    // whose embedded funcref-table slot the linker rebases when it merges the
    // per-TU funcref tables. `codeFuncIdx` / `instrIdx` are input-module-local,
    // matching DataPtrSite.
    struct FuncPtrReloc {
        size_t codeFuncIdx;
        size_t instrIdx;
    };
    const std::vector<FuncPtrReloc>& getFuncPtrRelocs() const { return funcPtrRelocs_; }
    // Number of funcref-table slots this TU allocated (table size).
    size_t funcTableSlotCount() const { return funcTableSlots_.size(); }

    // LANG-6.6-06: an address-constant pointer baked into a *data segment*'s
    // bytes (e.g. `static int *p = &obj;`). Unlike code-located i64.const data
    // pointers (Relocation/FuncPtrReloc), these live inside `module.datas`
    // payloads, so the linker rebases them by reading the segment bytes at
    // `byteOffset` rather than rewriting an instruction. `dataIndex` indexes
    // `module.datas`; `byteOffset` is the little-endian i64's offset within
    // that segment's `init`. Data pointers shift by the TU's data-rebase delta;
    // funcptr slots shift by the TU's table-slot delta.
    struct DataSegReloc {
        size_t dataIndex;
        size_t byteOffset;
    };
    const std::vector<DataSegReloc>& getDataSegDataRelocs() const { return dataSegDataRelocs_; }
    // #220: a data-segment site holding the address of an object this TU
    // only declares (`extern int v; int *p = &v;`). The segment bytes hold
    // the addend (the offset into the object); the linker adds the address
    // of the object named `name`, defined by another input. Written to the
    // object file as reloc.DATASYM (docs/object-format.md).
    struct DataSegSymReloc {
        size_t dataIndex;
        size_t byteOffset;
        std::string name;
    };
    const std::vector<DataSegSymReloc>& getDataSegSymRelocs() const { return dataSegSymRelocs_; }
    const std::vector<DataSegReloc>& getDataSegFuncPtrRelocs() const { return dataSegFuncPtrRelocs_; }

    // #152: names of exports that exist only as linker symbol-table entries —
    // the linkable-mode auto-export of each non-static function, each object's
    // address-global, the longjmp tag. The linker resolves against them, then
    // drops them so the final module exports just its interface (export_name,
    // visibility("default"), main).
    const std::vector<std::string>& getLinkOnlyExports() const { return linkOnlyExports_; }

    // #169: the largest alignment of any object in this TU's static data.
    size_t getDataMaxAlign() const { return dataAllocator_.maxAlign(); }

    // The functions this TU marks with
    // __attribute__((wvmcc_signature)), in source order, for the
    // `wvmcc.signatures` section (docs/object-format.md).
    const std::vector<wvmcc::link::SignatureRecord>& getSignatures() const { return signatures_; }

    // Codegen diagnostics accumulated across all functions (errors here mean
    // the emitted module is unsound — the driver should report and not ship it).
    const std::vector<wvmcc::Diagnostic>& getDiagnostics() const { return diagnostics_; }

    // #27: C name + definition span of each emitted function, keyed by its
    // index in module_.funcs — lets the driver turn an opaque `func[N]`
    // validator error into a named, located diagnostic.
    struct CodeFuncInfo {
        std::string name;
        std::optional<wvmcc::SourceSpan> span;
    };
    const std::unordered_map<size_t, CodeFuncInfo>& getCodeFuncInfo() const {
        return codeFuncInfo_;
    }

    // optimizations#6: after the wasm optimizer has run on a -c object
    // (ObjectOptimizer.hpp), the relocations it kept up to date replace the
    // ones codegen recorded, and the function names follow the functions:
    // `functionMap[i]` is the new index of function i, nullopt if it was
    // removed (an empty map changes nothing).
    void replaceRelocations(std::vector<Relocation> code, std::vector<FuncPtrReloc> funcPtrs,
                            std::vector<DataSegReloc> dataSegData,
                            std::vector<DataSegReloc> dataSegFuncPtrs,
                            std::vector<DataSegSymReloc> dataSegSyms);
    void remapCodeFuncInfo(const std::vector<std::optional<WasmVM::index_t>>& functionMap);

private:
    // #339: fill module_.names once the module is complete (see generate()).
    void fillNames();
    // #339: names recorded while the module is built, for fillNames(): the
    // locals of each defined function (by its index in module_.funcs), the
    // guard globals (by global index) and the data segments (by index in
    // module_.datas).
    std::map<WasmVM::index_t, std::map<WasmVM::index_t, std::string>> localNames_;
    std::map<WasmVM::index_t, std::string> guardGlobalNames_;
    std::map<WasmVM::index_t, std::string> dataNames_;
    std::vector<wvmcc::Diagnostic> diagnostics_;
    std::unordered_map<size_t, CodeFuncInfo> codeFuncInfo_;
    const wvmcc::parser::Semantic& semantic_;
    CompileMode compileMode_ = CompileMode::Linkable; // M2-D: default flipped from Freestanding
    // Resolved enum-constant values from the parser (see setEnumConstants).
    std::unordered_map<std::string, long long> enumConstants_{};

    // Code generation components
    TypeMap typeMap_;
    SymbolTable symbolTable_;
    TypeIndexCache typeIndexCache_;
    GlobalDataAllocator dataAllocator_;

    // Module being built
    WasmVM::WasmModule module_;

    // Monotonically increasing function index counter (imports + defs share one space)
    int nextFuncIndex_ = 0;

    // Function-name → type-idx (in module_.types) for every registered function.
    // Filled during firstPass() so indirect calls and `&func` know the FuncType.
    std::unordered_map<std::string, WasmVM::index_t> funcTypeIdx_;

    // Function-name → table-slot index (in funcref table 0). Interned lazily by
    // internFuncTableSlot() as function-pointer values are emitted, then
    // materialized into a funcref table + element segment by emitFuncTable().
    std::unordered_map<std::string, size_t> funcTableSlots_;

    // M2-E: data symbols (one per distinct string literal so far) and the
    // relocations collected from each FunctionCodegen.
    std::vector<DataSymbol> dataSymbols_;
    std::vector<Relocation> relocations_;
    // #79: function-pointer relocation sites collected across all functions.
    std::vector<FuncPtrReloc> funcPtrRelocs_;
    // Emit the funcref table + active element segment covering funcTableSlots_.
    void emitFuncTable();

    // Cross-TU extern data globals (M2): file-scope object definitions whose
    // address is exported as a Wasm global so other TUs' `extern` references
    // (imported address-globals) resolve to it at link time. Collected during
    // firstPass; materialized by materializeExportedDataGlobals().
    std::vector<std::pair<std::string, size_t>> exportedDataGlobals_;
    // #152: see getLinkOnlyExports().
    std::vector<std::string> linkOnlyExports_;
    // See getSignatures().
    std::vector<wvmcc::link::SignatureRecord> signatures_;
    // Record `name` when `attrs` carries wvmcc_signature.
    void recordSignature(const std::vector<wvmcc::parser::GnuAttribute>& attrs,
                         wvmcc::link::SignatureRecord::Kind kind, const std::string& name,
                         const wvmcc::parser::TypeNodePtr& returnType,
                         const std::vector<wvmcc::parser::Parameter>& params, bool isVariadic,
                         const std::optional<wvmcc::SourceSpan>& span);
    // Number of imported Wasm globals (defined globals are indexed after these).
    WasmVM::index_t importedGlobalCount() const;
    // Emit + export the address-globals collected in exportedDataGlobals_.
    void materializeExportedDataGlobals();

    // Hosted-environment state (issue #40). When the translation unit defines
    // `main`, ModuleCodegen pre-injects four sys_proc imports and emits a
    // hidden start-section wrapper that calls `main` with argc/argv before
    // forwarding the result to sys_proc.exit.
    bool hasMain_ = false;
    bool mainHasArgv_ = false;
    int mainFuncIndex_ = -1;
    int sysProcArgcIdx_ = -1;
    int sysProcArgvLenIdx_ = -1;
    int sysProcArgvIdx_ = -1;
    int sysProcExitIdx_ = -1;
    void scanForMain(const wvmcc::parser::TranslationUnitPtr& tu);
    void injectSysProcImports();
    void emitStartWrapper();

    // Extract the identifier name from a (possibly nested) declarator
    std::string getFuncName(const wvmcc::parser::DeclaratorPtr& decl) const;

    // Build WasmVM::FuncType from a function definition or extern declaration
    WasmVM::FuncType buildFuncTypeFromDef(const wvmcc::parser::FunctionDefPtr& funcDef) const;
    WasmVM::FuncType buildFuncTypeFromDecl(const wvmcc::parser::DeclarationPtr& decl) const;

    // First-pass: register types and symbols without generating bodies
    void registerExternalDecl(const wvmcc::parser::ExternalDeclPtr& decl);
    void registerFunctionDef(const wvmcc::parser::FunctionDefPtr& funcDef);
    void registerFunctionDeclaration(const wvmcc::parser::DeclarationPtr& decl);

    void setupMemory();
    // Highest memidx in use (see maxDataMemidx()). 1 unless a global requests
    // an explicit higher placement.
    uint8_t maxDataMemidx_ = 1;
    // #98: largest single shadow-stack frame across all functions in this TU.
    int stackGrowFuncIdx_ = -1;   // #300, see stackGrowFuncIndex()
    // Ensure memory `idx` is available for an explicit wvmcc_memidx(N) placement
    // and bump maxDataMemidx_. Freestanding: defines the memory locally (filling
    // gaps). Linkable: records the high-water mark only — the env.__memory_N
    // imports are appended later by materializeMemoryImports(). Always succeeds.
    bool ensureMemory(uint8_t idx);
    // Linkable only: append `env.__memory_N` imports for every placed memory
    // 2..maxDataMemidx_ (crt0 turns them into local memories). Runs after
    // firstPass, once all placements are known.
    void materializeMemoryImports();
    // #162: declare every memory a __builtin_wvmcc_memory_size/grow call names
    // (ensureMemory), before any body is emitted — so a linkable TU imports it
    // in materializeMemoryImports and every function's tag dispatch is sized
    // for it. Calls whose index is not a valid constant are left for the
    // emitter to diagnose.
    void scanMemoryBuiltins(const wvmcc::parser::TranslationUnitPtr& tu);
    // #162: apply memoryMaxPages_ to the locally defined memories
    // (freestanding), after finalizeFreestandingHeapBase has set their minimum.
    void applyMemoryMaxPages();
    std::map<uint32_t, uint64_t> memoryMaxPages_;
    bool checkMemoryClaims_ = false;   // #333
    void setupGlobals();
    // Freestanding mode only: patch the `__heap_base` const i64 global (slot
    // heapBaseGlobalIdx_, reserved early in setupGlobals) to
    // round_up_to_8(dataAllocator_.currentTop()), size mem[0] to hold all static
    // data including .bss (#99), and size mem[1] + initialize __stack_pointer to
    // the top of a stack large enough for the largest frame (#98). Called after
    // secondPass so the data and frame layout are finalized.
    void finalizeFreestandingHeapBase();
    // Linkable mode only (#99): emit a 1-byte marker data segment at the top of
    // the static region (dataAllocator_.currentTop()), so the .bss extent — which
    // otherwise produces no data segment — is visible to the linker's data-extent
    // scan, which sizes mem[0] and __heap_base. Reuses the existing per-TU data
    // rebasing in ModuleMerge. Called after secondPass.
    void emitLinkableDataTopMarker();
    void firstPass(const wvmcc::parser::TranslationUnitPtr& tu);

    // #77: register the runtime Wasm globals __stack_pointer / __heap_base as
    // GlobalScalar symbols so C references resolve to global.get/global.set,
    // and register every file-scope variable definition (storage in mem[0] +
    // GlobalMem symbol + optional initializer data segment). Runs inside the
    // file scope before function bodies are emitted.
    void registerGlobalVars(const wvmcc::parser::TranslationUnitPtr& tu);
    void registerGlobalVar(const wvmcc::parser::DeclarationPtr& decl);
    // #227: a file-scope initializer to encode into a data segment. One whose
    // encoding fails during registration is retried after all are registered.
    struct PendingInit {
        wvmcc::parser::DeclarationPtr decl;
        std::shared_ptr<wvmcc::parser::TypeNode> type;
        size_t addr;
        uint8_t memidx;
        size_t size;
        std::string name;   // #339: the object's C name
    };
    std::vector<PendingInit> retryInits_;
    // Encode p's initializer and emit its data segment (none if all zero).
    // Returns false, emitting nothing, when the initializer cannot be encoded.
    bool encodeAndEmitInit(const PendingInit& p);
    // Parse __attribute__((wvmcc_memidx(N))) on a file-scope declaration: returns
    // the validated placement memory N (2..14), or 0 if absent. Emits a
    // diagnostic for an invalid index and calls ensureMemory(N) on success.
    // Used by both the defining and `extern`-referencing paths so an annotated
    // extern (the shared-header idiom) reaches the right memory.
    uint8_t readPlacementMemidx(const wvmcc::parser::DeclarationPtr& decl);
    // Recursively encode a constant initializer (scalar Expr or braced List)
    // for `type` into `out` at byte offset `base` (little-endian). Returns
    // false if any leaf is not a compile-time constant we can encode.
    bool encodeConstInit(const wvmcc::parser::TypeNodePtr& type,
                         const wvmcc::parser::InitializerPtr& init,
                         size_t base, std::vector<std::byte>& out);
    // #228: the value of an arithmetic constant expression together with its
    // type: an integer of `bits` width and signedness `uns` (value in `i`,
    // reduced to that type), or a float / double (`f` / `d`).
    struct ArithConst {
        enum class K { Int, F32, F64 } k{K::Int};
        bool uns{false};
        unsigned bits{32};
        bool isBool{false};
        std::int64_t i{0};
        float f{0};
        double d{0};
    };
    // #228: fold an arithmetic constant expression with integer and floating
    // operands (6.6p8): constants, unary + and -, binary + - * /, and casts
    // between arithmetic types. Each step is done in its own type, rounded
    // to nearest, the way the generated code computes it at run time.
    // Returns false for anything else (the caller then tries other forms).
    bool foldArithConst(const wvmcc::parser::ExprPtr& e, ArithConst& out) const;
    // The arithmetic type of `t` (an integer, float or double), or false.
    bool arithTypeOf(const wvmcc::parser::TypeNodePtr& t, ArithConst& out) const;
    // Convert `v` to the arithmetic type `to` (6.3.1.2-6.3.1.5). False when a
    // floating value does not fit the integer type (undefined, 6.3.1.4p1).
    static bool convertArithConst(const ArithConst& v, const ArithConst& to, ArithConst& out);
    // The integer promotions (6.3.1.1p2) and the usual arithmetic
    // conversions (6.3.1.8p1) on the types of folded values.
    static ArithConst promoteInteger(ArithConst t);
    static ArithConst commonArithType(ArithConst a, ArithConst b);
    // #171: descend designators[from..] (`.m`, `[k]`) from the subobject
    // (off, type); nullopt if a component does not apply to the type.
    // #208: `lastBit`, when given, receives the bit-field placement of the
    // subobject reached (unset unless the last component names a bit-field).
    std::optional<std::pair<size_t, wvmcc::parser::TypeNodePtr>>
    descendDesignators(size_t off, wvmcc::parser::TypeNodePtr type,
                       const std::vector<wvmcc::parser::Designator>& ds, size_t from,
                       BitFieldInfo* lastBit = nullptr);
    // LANG-6.6-06: an address constant (6.6p9) — a pointer-valued expression
    // whose value is known at link time: `&obj`, array/function decay,
    // `&arr[k]`, `arr + k`, `&s.m`. `value` is the i64 to embed; `isFuncPtr`
    // distinguishes a tagged funcref-table slot (rebased by the table-slot
    // delta) from a mem[0] data address (rebased by the data delta). `pointee`
    // carries the element type so further pointer arithmetic can scale by it.
    struct AddrConst {
        std::int64_t value{0};
        bool isFuncPtr{false};
        wvmcc::parser::TypeNodePtr pointee;
        // #220: when set, `value` is an offset into the object of this name,
        // which another TU defines; the linker adds the object's address.
        std::string sym;
    };
    // A designated object/element (the operand of `&`, or an array/struct
    // sub-object): its mem[0] address and type, or a function designator.
    struct Designator {
        std::int64_t addr{0};
        wvmcc::parser::TypeNodePtr type;
        bool isFunc{false};
        size_t funcSlot{0};
        // #220: as AddrConst::sym — `addr` is relative to this object.
        std::string sym;
    };
    std::optional<AddrConst> evalAddressConstInit(const wvmcc::parser::ExprPtr& e);
    std::optional<Designator> evalDesignator(const wvmcc::parser::ExprPtr& e);
    // Materialize a file-scope compound literal as a static object: allocate
    // mem[0] storage, encode its initializer into an active data segment, and
    // return the object's address (nullopt if not a constant aggregate). Used by
    // evalAddressConstInit so `static int *p = (int[]){1,2,3};` works.
    std::optional<size_t> materializeCompoundLiteral(const wvmcc::parser::CompoundLiteral& cl);
    // Address-constant sites collected by encodeConstInit for the segment
    // currently being built: the byte offset within the object's buffer, and
    // whether it is a function pointer or (#220) the address of an object
    // named `sym` that another TU defines. Drained into dataSegDataRelocs_ /
    // dataSegFuncPtrRelocs_ / dataSegSymRelocs_ once the data segment (and thus
    // its module.datas index) exists.
    struct PendingAddrSite {
        size_t byteOffset;
        bool isFuncPtr;
        std::string sym;
    };
    std::vector<PendingAddrSite> pendingAddrSites_;
    // Record the pending sites of a segment just pushed at `dataIdx`.
    void drainPendingAddrSites(size_t dataIdx, const std::vector<PendingAddrSite>& sites);
    std::vector<DataSegReloc> dataSegDataRelocs_;
    std::vector<DataSegReloc> dataSegFuncPtrRelocs_;
    std::vector<DataSegSymReloc> dataSegSymRelocs_;

    // Wasm global indices for the two runtime globals (stable across modes):
    // __stack_pointer = 0, __heap_base = 1. Captured in setupGlobals().
    // #133: index of `env.__wvmcc_longjmp` in the tag index space, and whether
    // this TU defines it (true) or imports it (false). -1 = not needed here.
    int longjmpTagIdx_ = -1;
    bool longjmpTagDefined_ = false;
    WasmVM::index_t ensureLongjmpTag(bool defining);

    int stackPtrGlobalIdx_ = -1;
    std::map<size_t, std::vector<FrameInfo>> frames_;   // #13, see getFrames()
    int heapBaseGlobalIdx_ = -1;
    void secondPass(const wvmcc::parser::TranslationUnitPtr& tu);
    void emitFunctionDefinition(const wvmcc::parser::FunctionDefPtr& funcDef);
    void emitStringLiterals();
};

} // namespace wvmcc::codegen