#include <cstdint>
#include "FunctionCodegen.hpp"
#include "../parser/SetjmpSites.hpp"
#include "ModuleCodegen.hpp"
#include "../parser/AddressTakenAnalyzer.hpp"
#include "../parser/ConstExprEval.hpp"
#include <algorithm>
#include <functional>
#include <stdexcept>
#include <limits>
#include <unordered_map>

namespace wvmcc::codegen {

namespace {

// C "usual arithmetic conversions" subset over Wasm value types.
// f64 dominates everything; f32 dominates ints; i64 dominates i32.
WasmVM::ValueType arithCommonType(WasmVM::ValueType lhs, WasmVM::ValueType rhs) {
    if (lhs == WasmVM::ValueType::f64 || rhs == WasmVM::ValueType::f64) return WasmVM::ValueType::f64;
    if (lhs == WasmVM::ValueType::f32 || rhs == WasmVM::ValueType::f32) return WasmVM::ValueType::f32;
    if (lhs == WasmVM::ValueType::i64 || rhs == WasmVM::ValueType::i64) return WasmVM::ValueType::i64;
    return WasmVM::ValueType::i32;
}

} // namespace

// Emit a conversion instruction that turns `from` into `to`. Caller guarantees
// the value of type `from` is on top of the Wasm stack. No-op if from == to.
// `fromUnsigned` selects zero-extension / unsigned->float conversions when the
// source C type is unsigned (6.3.1.3/6.3.1.8): widening a sub-INT_MAX unsigned
// int to i64 must zero-extend, not sign-extend. `toUnsigned` selects the
// unsigned float->integer truncation when the target C type is unsigned
// (6.3.1.4): `(uint32_t)3e9` must give 3000000000, not saturate at INT32_MAX.
static void emitConvert(FunctionCodegen* fc, WasmVM::ValueType from, WasmVM::ValueType to,
                        bool fromUnsigned = false, bool toUnsigned = false) {
    if (from == to) return;
    using VT = WasmVM::ValueType;
    if (from == VT::i32 && to == VT::i64) {
        if (fromUnsigned) fc->emit(WasmVM::Instr::I64_extend_i32_u{});
        else              fc->emit(WasmVM::Instr::I64_extend_i32_s{});
        return;
    }
    if (from == VT::i64 && to == VT::i32) { fc->emit(WasmVM::Instr::I32_wrap_i64{}); return; }
    if (from == VT::i32 && to == VT::f32) {
        if (fromUnsigned) fc->emit(WasmVM::Instr::F32_convert_i32_u{}); else fc->emit(WasmVM::Instr::F32_convert_i32_s{}); return; }
    if (from == VT::i32 && to == VT::f64) {
        if (fromUnsigned) fc->emit(WasmVM::Instr::F64_convert_i32_u{}); else fc->emit(WasmVM::Instr::F64_convert_i32_s{}); return; }
    if (from == VT::i64 && to == VT::f32) {
        if (fromUnsigned) fc->emit(WasmVM::Instr::F32_convert_i64_u{}); else fc->emit(WasmVM::Instr::F32_convert_i64_s{}); return; }
    if (from == VT::i64 && to == VT::f64) {
        if (fromUnsigned) fc->emit(WasmVM::Instr::F64_convert_i64_u{}); else fc->emit(WasmVM::Instr::F64_convert_i64_s{}); return; }
    if (from == VT::f32 && to == VT::f64) { fc->emit(WasmVM::Instr::F64_promote_f32{}); return; }
    if (from == VT::f64 && to == VT::f32) { fc->emit(WasmVM::Instr::F32_demote_f64{}); return; }
    // Floating -> integer truncates toward zero (6.3.1.4).
    if (from == VT::f32 && to == VT::i32) {
        if (toUnsigned) fc->emit(WasmVM::Instr::I32_trunc_sat_f32_u{}); else fc->emit(WasmVM::Instr::I32_trunc_sat_f32_s{}); return; }
    if (from == VT::f64 && to == VT::i32) {
        if (toUnsigned) fc->emit(WasmVM::Instr::I32_trunc_sat_f64_u{}); else fc->emit(WasmVM::Instr::I32_trunc_sat_f64_s{}); return; }
    if (from == VT::f32 && to == VT::i64) {
        if (toUnsigned) fc->emit(WasmVM::Instr::I64_trunc_sat_f32_u{}); else fc->emit(WasmVM::Instr::I64_trunc_sat_f32_s{}); return; }
    if (from == VT::f64 && to == VT::i64) {
        if (toUnsigned) fc->emit(WasmVM::Instr::I64_trunc_sat_f64_u{}); else fc->emit(WasmVM::Instr::I64_trunc_sat_f64_s{}); return; }
    fc->emitUnimplemented("internal error: unsupported value-type conversion");   // #324: no C conversion reaches it
}

static bool isBoolTypeNode(const wvmcc::parser::TypeNodePtr& type);

// `toUnsigned` for a conversion into `type`. `_Bool` is excluded: its 0/1
// normalization runs on the truncated value, and the unsigned truncation would
// saturate a negative source to 0 where 6.3.1.2 requires 1.
static bool isUnsignedConversionTarget(const wvmcc::codegen::TypeMap& tm,
                                       const wvmcc::parser::TypeNodePtr& type) {
    return tm.isUnsignedScalarInteger(type) && !isBoolTypeNode(type);
}

// Conversion of a scalar to _Bool (6.3.1.2): 0 if the value compares equal to
// 0, and 1 otherwise — a normalization, not a truncation. Tested on the source
// representation, so a fraction (0.5), a wide integer's high bits or a pointer
// still count. Leaves an i32.
static void emitToBool(FunctionCodegen* fc, WasmVM::ValueType from) {
    switch (from.kind) {
        case WasmVM::ValueType::i64: fc->emit(WasmVM::Instr::I64_eqz{}); fc->emit(WasmVM::Instr::I32_eqz{}); break;
        case WasmVM::ValueType::f32: fc->emit(WasmVM::Instr::F32_const{0}); fc->emit(WasmVM::Instr::F32_ne{}); break;
        case WasmVM::ValueType::f64: fc->emit(WasmVM::Instr::F64_const{0}); fc->emit(WasmVM::Instr::F64_ne{}); break;
        default:                     fc->emit(WasmVM::Instr::I32_eqz{}); fc->emit(WasmVM::Instr::I32_eqz{}); break;
    }
}

// #233: the implicit conversion of a scalar of Wasm type `from` to `target`
// (assignment, initialization, argument, return): to _Bool by emitToBool,
// to any other type by emitConvert into `to`.
static void emitScalarConversion(FunctionCodegen* fc, const wvmcc::codegen::TypeMap& tm,
                                 WasmVM::ValueType from,
                                 const wvmcc::parser::TypeNodePtr& target,
                                 WasmVM::ValueType to, bool fromUnsigned) {
    if (isBoolTypeNode(target)) { emitToBool(fc, from); return; }
    emitConvert(fc, from, to, fromUnsigned, isUnsignedConversionTarget(tm, target));
}

// Extract a bit-field value from its storage unit (already loaded on the stack):
// logical shift right by bitOffset, mask to bitWidth, and sign-extend a signed
// field from its top bit. `isI64` selects i32/i64 instructions for the unit.
static void emitBitfieldExtract(FunctionCodegen* fc,
                                const wvmcc::codegen::BitFieldInfo& bi, bool isI64) {
    namespace I = WasmVM::Instr;
    unsigned w = bi.bitWidth;
    if (isI64) {
        if (bi.bitOffset) { fc->emit(I::I64_const{(WasmVM::i64_t)bi.bitOffset}); fc->emit(I::I64_shr_u{}); }
        if (w < 64) {
            fc->emit(I::I64_const{(WasmVM::i64_t)((((unsigned long long)1 << w) - 1))});
            fc->emit(I::I64_and{});
        }
        if (bi.isSigned && w < 64) {
            unsigned sh = 64 - w;
            fc->emit(I::I64_const{(WasmVM::i64_t)sh}); fc->emit(I::I64_shl{});
            fc->emit(I::I64_const{(WasmVM::i64_t)sh}); fc->emit(I::I64_shr_s{});
        }
    } else {
        if (bi.bitOffset) { fc->emit(I::I32_const{(WasmVM::i32_t)bi.bitOffset}); fc->emit(I::I32_shr_u{}); }
        if (w < 32) {
            fc->emit(I::I32_const{(WasmVM::i32_t)((1u << w) - 1u)});
            fc->emit(I::I32_and{});
        }
        if (bi.isSigned && w < 32) {
            unsigned sh = 32 - w;
            fc->emit(I::I32_const{(WasmVM::i32_t)sh}); fc->emit(I::I32_shl{});
            fc->emit(I::I32_const{(WasmVM::i32_t)sh}); fc->emit(I::I32_shr_s{});
        }
    }
}


FunctionCodegen::FunctionCodegen(const TypeMap& typeMap, SymbolTable& symbolTable,
                                 GlobalDataAllocator* dataAllocator,
                                 ModuleCodegen* moduleCg,
                                 const wvmcc::parser::Semantic* semantic)
    : typeMap_(typeMap), symbolTable_(symbolTable), dataAllocator_(dataAllocator),
      moduleCg_(moduleCg), semantic_(semantic) {}

WasmVM::WasmFunc FunctionCodegen::generate(const wvmcc::parser::FunctionDefPtr& funcDef,
                                             const wvmcc::parser::Semantic& semantic) {
    WasmVM::WasmFunc func;

    // Capture the function's name for the __func__ predefined identifier.
    currentFunctionName_.clear();
    for (auto cur = funcDef->declarator; cur;
         cur = (cur->inner.has_value() ? *cur->inner : nullptr)) {
        if (!cur->id.name.empty()) { currentFunctionName_ = cur->id.name; break; }
    }

    wvmcc::parser::AddressTakenAnalyzer analyzer;
    addressTaken_ = analyzer.analyze(funcDef);
    // The analyzer also flags `&funcname`. A function name binds to no local
    // or parameter, so it lands in `unresolvedNames`; function names don't
    // need a frame pointer / shadow-stack slot — Phase 4 routes them through
    // funcref tables instead. Drop any name that resolves to a known function.
    for (auto it = addressTaken_.unresolvedNames.begin();
         it != addressTaken_.unresolvedNames.end(); ) {
        if (symbolTable_.lookupFunction(*it).has_value())
            it = addressTaken_.unresolvedNames.erase(it);
        else ++it;
    }

    // Detect struct return: struct/union base type AND the return type is not a
    // pointer. The declarator chain is laid out outer→inner as
    //   [trailing suffix (Function)] → Identifier → [leading `*`s]
    // so the pointers that decorate the RETURN type sit BELOW the Identifier.
    // Look for a Pointer layer after the Identifier (a bare `break` at Function
    // would miss `T *f()`, whose `*` is below the identifier).
    bool hasReturnPointer = false;
    bool sawReturnIdentifier = false;
    for (auto cur = funcDef->declarator; cur;
         cur = (cur->inner.has_value() ? *cur->inner : nullptr)) {
        if (cur->kind == wvmcc::parser::Declarator::Kind::Identifier) {
            sawReturnIdentifier = true;
        } else if (sawReturnIdentifier
                   && cur->kind == wvmcc::parser::Declarator::Kind::Pointer) {
            hasReturnPointer = true;
            break;
        }
    }
    if (!hasReturnPointer) {
        for (const auto& ts : funcDef->specifiers.typeSpecifiers) {
            if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion
                && ts.su) {
                auto node = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                node->kind = (ts.su->kind == wvmcc::parser::StructOrUnionSpecifier::Kind::Struct)
                             ? wvmcc::parser::TypeNode::Kind::Struct
                             : wvmcc::parser::TypeNode::Kind::Union;
                node->su = ts.su;
                returnTypeNode_ = node;
                break;
            }
        }
        // A return type spelled as a typedef-name (e.g. `imaxdiv_t`, `div_t`)
        // carries no StructOrUnion specifier above. Resolve it through
        // Semantic so struct-by-value returns named via a typedef are still
        // routed through the hidden sret pointer rather than mis-lowered to a
        // scalar Wasm result.
        if (!returnTypeNode_ && semantic_) {
            auto resolved = semantic_->canonicalTypeRepr(funcDef->specifiers, nullptr);
            if (resolved && resolved->su
                && (resolved->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || resolved->kind == wvmcc::parser::TypeNode::Kind::Union)) {
                returnTypeNode_ = resolved;
            }
        }
    }
    bool isStructRet = returnTypeNode_ != nullptr;

    // Compute the Wasm result type so emitReturnStmt can coerce the
    // returned expression to match the function signature (e.g. `int`
    // → i64 when the function returns `ssize_t`).
    if (!isStructRet && semantic_) {
        // Same builder as ModuleCodegen::buildReturnTypeNode: the full
        // declarator's Function layer, so a returned pointer to an array or
        // to a function keeps its shape (#141).
        auto baseType = semantic_->functionReturnType(funcDef->specifiers, funcDef->declarator);
        if (!baseType) baseType = semantic_->canonicalTypeRepr(funcDef->specifiers, nullptr);
        if (baseType) {
            bool isVoid = baseType->kind == wvmcc::parser::TypeNode::Kind::Builtin
                          && !baseType->simple.empty()
                          && baseType->simple[0]
                             == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
            if (!isVoid) { returnWasmType_ = typeMap_.toWasmType(baseType); returnScalarType_ = baseType; }
        }
    }

    // Parameters occupy local indices 0..n-1 and are not in func.locals.
    symbolTable_.pushScope();
    int paramIdx = 0;
    if (isStructRet) {
        hiddenRetPtrLocal_ = paramIdx++; // param 0 is the hidden sret pointer
    }
    // C `(void)` parameter list means zero parameters — skip the synthetic
    // void parameter so its slot doesn't shift the local index space.
    auto isVoidParamList = [](const std::vector<wvmcc::parser::Parameter>& ps) {
        if (ps.size() != 1) return false;
        const auto& p = ps[0];
        if (p.declarator) return false;
        for (const auto& ts : p.specifiers.typeSpecifiers) {
            if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::Simple
                && ts.simple.size() == 1
                && ts.simple[0] == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void) {
                return true;
            }
        }
        return false;
    };
    const bool skipVoidParams = isVoidParamList(funcDef->params);
    // #123: a parameter whose address is taken must live in the frame like any
    // other address-taken object. Its incoming value arrives in a Wasm param
    // local, so it is copied into its slot once, before the body runs. The
    // slots cannot be allocated here — allocLocal() draws from the same local
    // index space the parameters are still occupying — so record them and do
    // it below, after `localIndexCounter_` has moved past the parameters.
    struct PendingParamSpill {
        std::string name;
        wvmcc::parser::TypeNodePtr type;
        int wasmLocal;
    };
    std::vector<PendingParamSpill> paramSpills;
    // #296: each parameter whose adjusted type is variably modified, with its
    // type as declared, for the bound evaluation on entry below.
    struct VmParam {
        wvmcc::parser::TypeNodePtr declared;
        wvmcc::parser::TypeNodePtr adjusted;
    };
    std::vector<VmParam> vmParams;
    std::size_t paramListIdx = 0;
    for (const auto& param : funcDef->params) {
        if (skipVoidParams) break;
        const std::size_t thisParamListIdx = paramListIdx++;
        if (param.declarator) {
            std::string pname;
            // Walk the declarator chain to find the bound identifier (the
            // outermost layer is empty for nested forms like `int (*op)(int,int)`).
            for (auto cur = param.declarator; cur;
                 cur = (cur->inner.has_value() ? *cur->inner : nullptr)) {
                if (!cur->id.name.empty()) { pname = cur->id.name; break; }
            }
            if (!pname.empty()) {
                wvmcc::parser::TypeNodePtr paramType;
                if (semantic_) {
                    // Use canonicalTypeRepr so typedef-named parameter types
                    // (e.g. `FILE *f` where `typedef struct FILE FILE;`)
                    // resolve to their underlying struct — otherwise member
                    // access on the parameter can't find field types and a
                    // pointer field wrongly defaults to i32. Falls back to
                    // buildTypeFromDeclaration internally when no typedef.
                    paramType = semantic_->canonicalTypeRepr(param.specifiers, param.declarator);
                }
                if (!paramType) {
                    for (const auto& ts : param.specifiers.typeSpecifiers) {
                        if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::Simple
                            && !ts.simple.empty()) {
                            auto node = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                            node->kind = wvmcc::parser::TypeNode::Kind::Builtin;
                            node->simple = ts.simple;
                            paramType = node;
                            break;
                        } else if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion
                                   && ts.su) {
                            auto node = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                            node->kind = (ts.su->kind == wvmcc::parser::StructOrUnionSpecifier::Kind::Struct)
                                         ? wvmcc::parser::TypeNode::Kind::Struct
                                         : wvmcc::parser::TypeNode::Kind::Union;
                            node->su = ts.su;
                            paramType = node;
                            break;
                        }
                    }
                    if (paramType && param.declarator->inner.has_value()
                        && *param.declarator->inner
                        && (*param.declarator->inner)->kind == wvmcc::parser::Declarator::Kind::Pointer) {
                        auto ptrNode = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                        ptrNode->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                        ptrNode->pointee = paramType;
                        paramType = ptrNode;
                    }
                }
                // Parameter type adjustment (6.7.6.3p7,p8): a parameter
                // declared "array of T" is adjusted to "pointer to T", and one
                // declared "function returning T" to "pointer to function".
                // The argument is passed as a (tagged) pointer value, so the
                // parameter must be a pointer for indexing/deref to dispatch on
                // the tag and for sizeof to see a pointer (LANG-6.7.6.3-03).
                const auto declaredType = paramType;
                {
                    auto adj = paramType;
                    while (adj && adj->kind == wvmcc::parser::TypeNode::Kind::Qualified)
                        adj = adj->pointee;
                    if (adj && adj->kind == wvmcc::parser::TypeNode::Kind::Array) {
                        auto p = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                        p->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                        p->pointee = adj->element;
                        paramType = p;
                    } else if (adj && adj->kind == wvmcc::parser::TypeNode::Kind::Function) {
                        auto p = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                        p->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                        p->pointee = adj;
                        paramType = p;
                    }
                }
                if (wvmcc::parser::ConstExprEvaluator::isVmType(paramType))
                    vmParams.push_back({declaredType, paramType});
                ScalarLocal info;
                info.type = paramType;
                info.isAddressTaken = false;
                info.localIndex = paramIdx;
                symbolTable_.define(pname, info);
                localNames_[(WasmVM::index_t)paramIdx] = pname;   // #339

                // Aggregates are excluded: a struct parameter is not passed by
                // value here in the first place (its own defect, unrelated to
                // the address-of one), so spilling the value it does carry
                // would trade one wrong answer for another.
                bool isAggregate = paramType
                    && (paramType->kind == wvmcc::parser::TypeNode::Kind::Struct
                        || paramType->kind == wvmcc::parser::TypeNode::Kind::Union
                        || paramType->kind == wvmcc::parser::TypeNode::Kind::Array);
                if (!isAggregate && isAddressTakenParam(thisParamListIdx, pname)) {
                    paramSpills.push_back({pname, paramType, paramIdx});
                }
            }
        }
        ++paramIdx;
    }
    // Variadic callees receive a hidden trailing i64 spill-base pointer.
    // It occupies the next param slot but has no C-level name.
    if (funcDef->isVariadic) {
        vaArgsPtrLocal_ = paramIdx++;
    }
    localIndexCounter_ = paramIdx; // locals start after params

    // Allocate frame-pointer local early so its index is fixed; frameSize_ is
    // computed lazily as address-taken variables are encountered.
    if (!addressTaken_.empty()) {
        framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
    }

    // #123: give each address-taken parameter its frame slot, rebind the name
    // to it, and copy the incoming Wasm parameter in. These stores are the
    // first thing in the body, so they land immediately after the shadow-stack
    // prologue that establishes the frame pointer.
    for (const auto& spill : paramSpills) {
        int offset = allocLocal(spill.type, /*isAddressTaken=*/true);
        MemoryLocal info;
        info.type = spill.type;
        info.frameOffset = (size_t)offset;
        symbolTable_.define(spill.name, info);

        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)offset});
        emit(WasmVM::Instr::I64_add{});
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)spill.wasmLocal});
        emit(typeMap_.makeStore(spill.type, 1));
    }

    // #296: on entry, the size expressions of each variably modified parameter
    // are evaluated (6.9.1p10): after the spills above, so a bound reads an
    // address-taken parameter where the body does, and before the body and
    // its goto/setjmp dispatch, so once per call (D4). In parameter order,
    // outer first (D3). The outermost bound, which adjustment removed, is
    // evaluated for its side effects only and may be 0 (D2, D5); the others
    // trap when not greater than zero (emitVlaCount), and the type when past
    // 2^60 bytes (#295 D13). A parameter allocates nothing, so it needs no
    // frame and no SP save.
    for (const auto& vp : vmParams) {
        auto declared = vp.declared;
        while (declared && declared->kind == wvmcc::parser::TypeNode::Kind::Qualified)
            declared = declared->pointee;
        if (declared && declared->kind == wvmcc::parser::TypeNode::Kind::Array
            && declared->sizeExpr.has_value() && *declared->sizeExpr
            && !wvmcc::parser::ConstExprEvaluator::isIntegerConstantExpr(*declared->sizeExpr)) {
            emitExpr(*declared->sizeExpr, false);
            if (exprLeavesValue(*declared->sizeExpr)) emit(WasmVM::Instr::Drop{});
        }
        emitVlaBounds(vp.adjusted);
        emitVlaSizeChecks(vp.adjusted, /*pushTop=*/false);
    }

    // #133: label every setjmp site before the goto analysis, so the labels are
    // real to it. Rewrites the body in place, wrapping each setjmp-owning
    // statement in a synthetic LabelStmt.
    setjmpSites_ = wvmcc::parser::setjmpsites::markSetjmpSites(funcDef->body);

    analyzeGotoLabels(funcDef->body);
    analyzeVlaScopes(funcDef->body);   // #294

    if (usesSetjmp()) {
        // No `goto` in the source names these labels — the branch comes from the
        // catch handler at the dispatch loop's foot, which always reaches them
        // from the top of the function. So they are entry targets by
        // construction, which is what routes the resume down into whatever
        // nested scope the setjmp sits in.
        for (const auto& name : setjmpSites_.labels) {
            functionLabels_.insert(name);
            idOf(name);
            entryTargets_.insert(name);
        }
        prepareSetjmp();
    }

    emitItemsWithGotoLift(funcDef->body);

    symbolTable_.popScope();

    // #294: a function that declares a VLA gets a frame, so that its epilogue
    // (SP = fp, #300) releases the VLAs still live at a return.
    if (hasVla_ && frameSize_ == 0) frameSize_ = 8;

    // Wrap body with shadow-stack prologue/epilogue when needed.
    if (framePointerLocal_ != -1 && frameSize_ > 0) {
        // #180: frame offsets are aligned only relative to the frame pointer,
        // so the frame pointer itself must be aligned for objects to sit at a
        // multiple of their alignment (6.2.8p1). Every write to
        // __stack_pointer keeps it a multiple of kMaxFundamentalAlign, so
        // rounding the frame size keeps SP, and every fp = SP, aligned.
        frameSize_ = (frameSize_ + kMaxFundamentalAlign - 1) & ~(kMaxFundamentalAlign - 1);
        frameEmitted_ = true;   // #13
        auto prologue = generatePrologue();
        const auto epilogue = generateEpilogue();
        // #155: every `return` gets the epilogue for the final frame size,
        // inserted just before its `return` instruction. Frame space laid out
        // after the return in source order is freed on that path too.
        const size_t prologueLen = prologue.size();
        std::vector<WasmVM::WasmInstr> body = std::move(prologue);
        size_t from = 0;
        for (size_t site : returnSites_) {
            body.insert(body.end(), instrBuffer_.begin() + from, instrBuffer_.begin() + site);
            body.insert(body.end(), epilogue.begin(), epilogue.end());
            from = site;
        }
        body.insert(body.end(), instrBuffer_.begin() + from, instrBuffer_.end());
        // Append epilogue at end for void/fallthrough paths.
        body.insert(body.end(), epilogue.begin(), epilogue.end());
        // Every previously-recorded data-pointer site (M2-E) was indexed
        // against the bare body. Shift each past the prologue and past the
        // epilogues inserted before it, so it still points at the same
        // `i64.const` instruction in the final body the linker will see.
        auto shifted = [&](size_t idx) {
            size_t before = 0;
            while (before < returnSites_.size() && returnSites_[before] <= idx) ++before;
            return idx + prologueLen + epilogue.size() * before;
        };
        for (auto& site : dataPtrSites_) {
            site.instrIdx = shifted(site.instrIdx);
        }
        for (auto& site : funcPtrSites_) {
            site.instrIdx = shifted(site.instrIdx);
        }
        instrBuffer_ = std::move(body);
    }

    // A non-void function may fall off the end (e.g. `main` with no explicit
    // return — 5.1.2.2.3 — or a switch whose cases all return). Wasm still
    // requires a result value on the stack at the function End, so push a
    // default zero of the return type. On paths that already returned this is
    // unreachable and harmless.
    if (returnWasmType_.has_value()) {
        switch (returnWasmType_->kind) {
            case WasmVM::ValueType::i32: emit(WasmVM::Instr::I32_const{0}); break;
            case WasmVM::ValueType::i64: emit(WasmVM::Instr::I64_const{0}); break;
            case WasmVM::ValueType::f32: emit(WasmVM::Instr::F32_const{0}); break;
            case WasmVM::ValueType::f64: emit(WasmVM::Instr::F64_const{0}); break;
            default: break;
        }
    }

    // #295 D3: a constant size taken of a VLA type would silently treat it as
    // one element.
    if (auto bound = typeMap_.takeVlaSizeQuery()) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: a variable length array type was given a constant size";
        d.span = bound->span;
        diagnostics_.push_back(std::move(d));
    }

    instrBuffer_.push_back(WasmVM::Instr::End{});
    if (framePointerLocal_ >= 0) localNames_[(WasmVM::index_t)framePointerLocal_] = "$fp";   // #339
    func.locals = localTypes_;
    func.body = instrBuffer_;
    return func;
}

int FunctionCodegen::allocRawLocal(WasmVM::ValueType valType) {
    int idx = localIndexCounter_++;
    localTypes_.push_back(valType);
    return idx;
}

int FunctionCodegen::allocLocal(const wvmcc::parser::TypeNodePtr& type, bool isAddressTaken,
                                size_t minAlign) {
    if (isAddressTaken) {
        // Lazily allocate the frame-pointer local the first time a shadow-stack slot is needed.
        // (generate() pre-allocates it when address-taken vars are known, but struct variables
        //  that are always memory-resident may require it even without explicit address-of.)
        if (framePointerLocal_ == -1) {
            framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
        }
        size_t align = type ? typeMap_.byteAlignment(type) : 1;
        size_t size  = type ? typeMap_.byteSize(type)      : 4;
        // #169: a declared _Alignas stricter than the type's alignment, or a
        // type over-aligned by _Alignas on a member, needs the frame itself
        // aligned (the offset is only aligned relative to the frame pointer).
        if (minAlign > align) {
            align = minAlign;
            if (align > frameRealign_) frameRealign_ = align;
        }
        noteFrameAlignment(align);
        if (align > 1) {
            frameSize_ = (frameSize_ + align - 1) & ~(align - 1);
        }
        int offset = (int)frameSize_;
        frameSize_ += size;
        frameObjects_.push_back({(size_t)offset, size});   // #13
        return offset;
    }
    int idx = localIndexCounter_++;
    if (type) {
        localTypes_.push_back(typeMap_.toWasmType(type));
    } else {
        localTypes_.push_back(WasmVM::ValueType::i32);
    }
    return idx;
}

static wvmcc::parser::TypeNodePtr stripQualified(wvmcc::parser::TypeNodePtr t) {
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified) t = t->pointee;
    return t;
}

// #294, #295: the VLA and variably modified type predicates (ConstExprEvaluator).
using wvmcc::parser::ConstExprEvaluator;
static bool hasVariableBound(const wvmcc::parser::TypeNodePtr& t) { return ConstExprEvaluator::hasVariableBound(t); }
static bool isVlaType(const wvmcc::parser::TypeNodePtr& t) { return ConstExprEvaluator::isVlaType(t); }
static bool isVmType(const wvmcc::parser::TypeNodePtr& t) { return ConstExprEvaluator::isVmType(t); }

// #294, #295: a declaration that allocates a VLA on the shadow stack: a
// block-scope object, with no static or thread storage duration and no
// linkage, whose type is a VLA type.
static bool allocatesVla(const wvmcc::parser::Declaration& v, const wvmcc::parser::TypeNodePtr& type) {
    using wvmcc::parser::StorageClass;
    return v.declarator
        && !v.specifiers.hasStorage(StorageClass::Typedef)
        && !v.specifiers.hasStorage(StorageClass::Static)
        && !v.specifiers.hasStorage(StorageClass::ThreadLocal)
        && !v.specifiers.hasStorage(StorageClass::Extern)
        && isVlaType(type);
}

void FunctionCodegen::emit(const WasmVM::WasmInstr& instr) {
    instrBuffer_.push_back(instr);
    switch (instr.opcode) {
    case WasmVM::Opcode::Block:
    case WasmVM::Opcode::Loop:
    case WasmVM::Opcode::If:
    case WasmVM::Opcode::Try_table:   // #181: opens a label like block does
        ++currentBlockDepth_;
        break;
    case WasmVM::Opcode::End:
        --currentBlockDepth_;  // may go negative for the function-body End; harmless
        break;
    default:
        break;
    }
}

// Trap on an unhandled/erroneous construct AND record an error diagnostic.
// Design contract (lowering-plan.md Step 5.1): no silent wrong code — every
// unimplemented emitExpr/emitStmt branch must surface a diagnostic, not just
// emit a bare `unreachable` that the validator later rejects opaquely.
void FunctionCodegen::emitUnimplemented(const std::string& message,
                                        std::optional<wvmcc::SourceSpan> span) {
    emit(WasmVM::Instr::Unreachable{});
    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = message;
    d.span = span;
    diagnostics_.push_back(std::move(d));
}

void FunctionCodegen::emitGlobalMemAddr(const GlobalMem& gm) {
    if (gm.isImport) {
        // Cross-TU extern: address carried by an imported Wasm global.
        emit(WasmVM::Instr::Global_get{(WasmVM::index_t)gm.importGlobalIndex});
    } else {
        // A file-scope object's absolute mem[0] address. Record the site so the
        // linker rebases this constant when the TU's data is relocated (M2-L8)
        // — otherwise BSS/zero-init globals (e.g. malloc's __heap_offset, which
        // has no data segment) collide with other TUs' data.
        dataPtrSites_.push_back({instrBuffer_.size(), gm.address});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)gm.address});
    }
}

// #79: emit a function-pointer value for `name` — a tagged i64 carrying the
// function's funcref-table slot (high nibble = kFuncPtrTag, low bits = slot),
// called through `call_indirect`. The slot is interned lazily; the embedded
// constant is recorded as a relocation site so the linker can rebase it when
// per-TU funcref tables are merged into one.
void FunctionCodegen::emitFuncPtrValue(const std::string& name) {
    size_t slot = moduleCg_ ? moduleCg_->internFuncTableSlot(name) : 0;
    funcPtrSites_.push_back({instrBuffer_.size(), name});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(kFuncPtrTag | (int64_t)slot)});
}

void FunctionCodegen::pushLoop(int breakDepthAtOpen, int continueDepthAtOpen) {
    ControlFlowEntry e;
    e.kind = ControlFlowEntry::Loop;
    e.breakDepth = breakDepthAtOpen;
    e.continueDepth = continueDepthAtOpen;
    e.breakVla = e.continueVla = vlaLive_.size();
    controlFlowStack_.push(e);
}

void FunctionCodegen::pushSwitch() {
    ControlFlowEntry e;
    e.kind = ControlFlowEntry::Switch;
    e.breakDepth    = currentBlockDepth_;       // outer break block, after open
    e.continueDepth = -1;
    e.breakVla = e.continueVla = vlaLive_.size();
    controlFlowStack_.push(e);
}

void FunctionCodegen::popControlFlow() {
    if (!controlFlowStack_.empty()) controlFlowStack_.pop();
}

WasmVM::index_t FunctionCodegen::breakDepth() const {
    if (controlFlowStack_.empty()) return 0;
    return (WasmVM::index_t)(currentBlockDepth_ - controlFlowStack_.top().breakDepth);
}

WasmVM::index_t FunctionCodegen::continueDepth() const {
    // Continue skips Switch entries to find the nearest enclosing Loop
    // (C semantics: `continue` inside a switch refers to the enclosing loop).
    auto stk = controlFlowStack_;
    while (!stk.empty()) {
        const auto& e = stk.top();
        if (e.kind == ControlFlowEntry::Loop) {
            return (WasmVM::index_t)(currentBlockDepth_ - e.continueDepth);
        }
        stk.pop();
    }
    return 0;
}

std::vector<WasmVM::WasmInstr> FunctionCodegen::generatePrologue() {
    // #300: shadow-stack frame setup. The shadow stack grows upward from 0, so
    // the frame pointer is the current SP (the low end of the frame), the
    // frame is [fp, fp + frameSize), and memory-resident locals at frameOffset
    // `o` live at `fp + o`. SP moves to the frame's end once mem[1] is known
    // to reach it (appendStackReserve).
    //
    //   global.get __stack_pointer   ; fp = SP
    //   local.tee  fp_local
    //   i64.const  frameSize
    //   i64.add                      ; end = fp + frameSize
    //   local.set  end_local
    //   <reserve end>                ; grow mem[1] when end is past its size
    //   local.get  end_local
    //   global.set __stack_pointer   ; SP = end
    constexpr WasmVM::index_t kStackPtrIdx = 0;
    std::vector<WasmVM::WasmInstr> p;
    if (frameEndLocal_ < 0) frameEndLocal_ = allocRawLocal(WasmVM::ValueType::i64);
    if (frameRealign_ > 0) {
        // #169: the frame holds an _Alignas-aligned object, so the frame pointer
        // itself is aligned up to that alignment; the caller's SP is kept for
        // the epilogue.
        //   global.get __stack_pointer; local.tee saved_sp
        //   i64.const align-1; i64.add; i64.const -align; i64.and
        //   local.tee fp_local; ...as the plain case from i64.const frameSize
        if (savedSpLocal_ < 0) savedSpLocal_ = allocRawLocal(WasmVM::ValueType::i64);
        p.push_back(WasmVM::Instr::Global_get{kStackPtrIdx});
        p.push_back(WasmVM::Instr::Local_tee{(WasmVM::index_t)savedSpLocal_});
        p.push_back(WasmVM::Instr::I64_const{(WasmVM::i64_t)frameRealign_ - 1});
        p.push_back(WasmVM::Instr::I64_add{});
        p.push_back(WasmVM::Instr::I64_const{-(WasmVM::i64_t)frameRealign_});
        p.push_back(WasmVM::Instr::I64_and{});
    } else {
        p.push_back(WasmVM::Instr::Global_get{kStackPtrIdx});
    }
    p.push_back(WasmVM::Instr::Local_tee{(WasmVM::index_t)framePointerLocal_});
    p.push_back(WasmVM::Instr::I64_const{(WasmVM::i64_t)frameSize_});
    p.push_back(WasmVM::Instr::I64_add{});
    p.push_back(WasmVM::Instr::Local_set{(WasmVM::index_t)frameEndLocal_});
    appendStackReserve(p, frameEndLocal_);
    p.push_back(WasmVM::Instr::Local_get{(WasmVM::index_t)frameEndLocal_});
    p.push_back(WasmVM::Instr::Global_set{kStackPtrIdx});
    return p;
}

// #300: make mem[1] reach the byte address in `endLocal` (an untagged mem[1]
// address, the new SP) before SP moves there. The compare is inline; only the
// rare grow goes out of line to the module's __wvmcc_stack_grow, which grows
// mem[1] by exactly the pages needed and traps (unreachable) if it cannot.
//   local.get end; memory.size 1; i64.const 16; i64.shl; i64.gt_u
//   if; local.get end; call __wvmcc_stack_grow; end
void FunctionCodegen::appendStackReserve(std::vector<WasmVM::WasmInstr>& out, int endLocal) {
    out.push_back(WasmVM::Instr::Local_get{(WasmVM::index_t)endLocal});
    out.push_back(WasmVM::Instr::Memory_size{1});
    out.push_back(WasmVM::Instr::I64_const{16});
    out.push_back(WasmVM::Instr::I64_shl{});
    out.push_back(WasmVM::Instr::I64_gt_u{});
    out.push_back(WasmVM::Instr::If{std::nullopt});
    out.push_back(WasmVM::Instr::Local_get{(WasmVM::index_t)endLocal});
    // A FunctionCodegen without a module (unit tests) has no helper to call.
    out.push_back(WasmVM::Instr::Call{moduleCg_ ? moduleCg_->stackGrowFuncIndex() : 0});
    out.push_back(WasmVM::Instr::End{});
}

void FunctionCodegen::emitStackReserve(int endLocal) {
    std::vector<WasmVM::WasmInstr> seq;
    appendStackReserve(seq, endLocal);
    for (const auto& i : seq) emit(i);
}

std::vector<WasmVM::WasmInstr> FunctionCodegen::generateEpilogue() {
    // shadow-stack frame teardown (#300): SP = fp, the caller's SP.
    constexpr WasmVM::index_t kStackPtrIdx = 0;
    std::vector<WasmVM::WasmInstr> e;
    if (frameRealign_ > 0) {
        // #169: a realigned frame restores the caller's SP it saved.
        e.push_back(WasmVM::Instr::Local_get{(WasmVM::index_t)savedSpLocal_});
        e.push_back(WasmVM::Instr::Global_set{kStackPtrIdx});
        return e;
    }
    e.push_back(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
    e.push_back(WasmVM::Instr::Global_set{kStackPtrIdx});
    return e;
}

void FunctionCodegen::emitExpr(const wvmcc::parser::ExprPtr& expr, bool needLValue) {
    if (!expr) return;

    using K = wvmcc::parser::Expr::Kind;
    switch (expr->kind) {
    case K::Integer:
        emitIntegerLiteral(static_cast<const wvmcc::parser::IntegerLiteral&>(*expr));
        break;
    case K::Char:
        emitCharLiteral(static_cast<const wvmcc::parser::CharLiteral&>(*expr));
        break;
    case K::Float:
        emitFloatLiteral(static_cast<const wvmcc::parser::FloatLiteral&>(*expr));
        break;
    case K::Ident:
        emitIdentifierExpr(static_cast<const wvmcc::parser::IdentifierExpr&>(*expr), needLValue);
        break;
    case K::Binary:
        emitBinaryExpr(static_cast<const wvmcc::parser::BinaryExpr&>(*expr), needLValue);
        break;
    case K::Unary:
        emitUnaryExpr(static_cast<const wvmcc::parser::UnaryExpr&>(*expr), needLValue);
        break;
    case K::PostfixUnary:
        emitPostfixUnaryExpr(static_cast<const wvmcc::parser::PostfixUnaryExpr&>(*expr), needLValue);
        break;
    case K::Cast:
        emitCastExpr(static_cast<const wvmcc::parser::CastExpr&>(*expr));
        break;
    case K::String:
        emitStringLiteral(static_cast<const wvmcc::parser::StringLiteral&>(*expr));
        break;
    case K::Call:
        emitCallExpr(static_cast<const wvmcc::parser::CallExpr&>(*expr));
        break;
    case K::Member:
        emitMemberAccessExpr(static_cast<const wvmcc::parser::MemberExpr&>(*expr), needLValue);
        break;
    case K::Index:
        emitArrayIndexExpr(static_cast<const wvmcc::parser::IndexExpr&>(*expr), needLValue);
        break;
    case K::CompoundLiteral:
        emitCompoundLiteralExpr(static_cast<const wvmcc::parser::CompoundLiteral&>(*expr), needLValue);
        break;
    case K::Ternary: {
        const auto& t = static_cast<const wvmcc::parser::TernaryExpr&>(*expr);
        if (!moduleCg_) { emitUnimplemented("internal error: ternary expression requires module context", expr->span); break; }   // #324

        // #174: both operands void (6.5.15p3) — the result is void (p5), so
        // the `if` has no result type and each arm pushes nothing.
        if (exprIsVoid(expr)) {
            emitExpr(t.cond, false);
            auto cvt = getExprType(t.cond);
            if (cvt == WasmVM::ValueType::i64) {
                emit(WasmVM::Instr::I64_const{0});
                emit(WasmVM::Instr::I64_ne{});
            } else if (cvt == WasmVM::ValueType::f32) {
                emit(WasmVM::Instr::F32_const{0.0f});
                emit(WasmVM::Instr::F32_ne{});
            } else if (cvt == WasmVM::ValueType::f64) {
                emit(WasmVM::Instr::F64_const{0.0});
                emit(WasmVM::Instr::F64_ne{});
            }
            emit(WasmVM::Instr::If{std::nullopt});
            emitExpr(t.thenExpr, false);
            emit(WasmVM::Instr::Else{});
            emitExpr(t.elseExpr, false);
            emit(WasmVM::Instr::End{});
            break;
        }

        // A struct or union result (6.5.15p3: both operands the same
        // struct/union type) is the chosen *object*, and an aggregate travels
        // as its address here. Each branch yields its operand's address,
        // tagged, so the consumer — a copy, a member read, an argument — can
        // dispatch on it whichever memory the chosen object is in; addressKind
        // calls the whole expression Dynamic to match. Picking an arithmetic
        // result type for it produced a meaningless i32 and a copy from a
        // bogus address (#138).
        const bool aggregate = isStructOrUnionExpr(t.thenExpr);

        // Result type: common arithmetic of the two branches. Use
        // typed if-else returning that type.
        auto thenVt = getExprType(t.thenExpr);
        auto elseVt = getExprType(t.elseExpr);
        // Pick the wider type.
        auto common = aggregate ? WasmVM::ValueType::i64
                    : (thenVt == WasmVM::ValueType::f64 || elseVt == WasmVM::ValueType::f64) ? WasmVM::ValueType::f64
                    : (thenVt == WasmVM::ValueType::f32 || elseVt == WasmVM::ValueType::f32) ? WasmVM::ValueType::f32
                    : (thenVt == WasmVM::ValueType::i64 || elseVt == WasmVM::ValueType::i64) ? WasmVM::ValueType::i64
                    :                                                                          WasmVM::ValueType::i32;

        // A typed-result `if` yields the value directly. (It used to write into
        // a result local instead, because the interpreter mishandled a
        // typed-result block sitting above other operands — #120. WasmVM fixed
        // that in v1.5, which wvmcc now requires, and a probe on both
        // interpreters confirmed it before this was restored.)
        WasmVM::FuncType blockType;
        blockType.results.push_back(common);
        const WasmVM::index_t resultBlock = moduleCg_->internFuncType(blockType);

        // Emit cond, normalize to i32, then the typed if.
        emitExpr(t.cond, false);
        auto condVt = getExprType(t.cond);
        if (condVt == WasmVM::ValueType::i64) {
            emit(WasmVM::Instr::I64_const{0});
            emit(WasmVM::Instr::I64_ne{});
        } else if (condVt == WasmVM::ValueType::f32) {
            emit(WasmVM::Instr::F32_const{0.0f});
            emit(WasmVM::Instr::F32_ne{});
        } else if (condVt == WasmVM::ValueType::f64) {
            emit(WasmVM::Instr::F64_const{0.0});
            emit(WasmVM::Instr::F64_ne{});
        }
        emit(WasmVM::Instr::If{resultBlock});
        if (aggregate) {
            emitExpr(t.thenExpr, /*needLValue=*/true);
            emitApplyTag(addressKind(t.thenExpr.get()));
        } else {
            emitExpr(t.thenExpr, false);
            // Each arm converts to the common type with its own signedness
            // (6.5.15p5 applies the usual arithmetic conversions): an unsigned
            // arm zero-extends and uses the unsigned int->float form (#158).
            emitConvert(this, thenVt, common,
                        typeMap_.isUnsignedScalarInteger(getExprTypeNode(t.thenExpr)));
        }
        emit(WasmVM::Instr::Else{});
        if (aggregate) {
            emitExpr(t.elseExpr, /*needLValue=*/true);
            emitApplyTag(addressKind(t.elseExpr.get()));
        } else {
            emitExpr(t.elseExpr, false);
            emitConvert(this, elseVt, common,
                        typeMap_.isUnsignedScalarInteger(getExprTypeNode(t.elseExpr)));
        }
        emit(WasmVM::Instr::End{});
        break;
    }
    case K::Sizeof: {
        // `sizeof(type-name)` or `sizeof expr` → compile-time byte size as
        // size_t (i64 on wasm64). The operand expression is NOT evaluated
        // (C 6.5.3.4). For the type-name form, resolve the parsed specifiers
        // through Semantic so struct tags / typedef-names complete to their
        // definition (the parser-built `type` field is only a placeholder).
        const auto& so = static_cast<const wvmcc::parser::SizeofExpr&>(*expr);
        wvmcc::parser::TypeNodePtr opType;
        if (so.typeSpecs.has_value() && semantic_) {
            opType = semantic_->canonicalTypeRepr(*so.typeSpecs, nullptr);
        } else if (so.type.has_value()) {
            opType = *so.type;
        } else if (so.expr && so.expr->kind == K::String) {
            // `sizeof "literal"` is the array length incl. the NUL (6.5.3.4):
            // the array does NOT decay to a pointer here, so don't go through
            // getExprTypeNode (which reports the decayed `char *`).
            const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(*so.expr);
            // #168: elements of the literal's type, not bytes.
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)((sl.elementCount() + 1) * (size_t)sl.elemSize)});
            break;
        } else {
            opType = getExprTypeNode(so.expr);
        }
        if (!opType) {
            emitUnimplemented("internal error: cannot determine operand type of sizeof", expr->span);   // #324: Semantic
            break;
        }
        if (isVlaType(opType)) {
            // #294, #295 D6, 6.5.3.4p2: a VLA operand is evaluated, and the
            // result is its run-time size. A type name's bounds are evaluated
            // here (6.8p3); an expression is evaluated for its side effects
            // and its value dropped (an identifier has none). The size of an
            // object's type is fixed where it was declared (6.7.6.2p5).
            if (!so.expr) {
                emitVlaBounds(opType);
                emitVlaSizeChecks(opType, /*pushTop=*/true);
                break;
            }
            if (so.expr->kind != K::Ident) {
                emitExpr(so.expr, /*needLValue=*/true);
                emit(WasmVM::Instr::Drop{});
            }
            emitTypeSize(opType);
            break;
        }
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)typeMap_.byteSize(opType)});
        break;
    }
    case K::AlignOf: {
        // `_Alignof(type-name)` → compile-time alignment as size_t (i64).
        const auto& ao = static_cast<const wvmcc::parser::AlignOfExpr&>(*expr);
        wvmcc::parser::TypeNodePtr opType;
        if (ao.typeSpecs.has_value() && semantic_) {
            opType = semantic_->canonicalTypeRepr(*ao.typeSpecs, nullptr);
        } else {
            opType = ao.type;
        }
        if (!opType) {
            emitUnimplemented("internal error: _Alignof missing type", expr->span);   // #324: Parser/Semantic
            break;
        }
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)typeMap_.byteAlignment(opType)});
        break;
    }
    case K::GenericSelection: {
        // C 6.5.1.1: a generic selection lowers to its selected association; the
        // controlling expression is NOT evaluated.
        const auto& g = static_cast<const wvmcc::parser::GenericSelectionExpr&>(*expr);
        auto chosen = selectGenericAssociation(g);
        if (!chosen) {
            emitUnimplemented("internal error: no _Generic association matches the controlling type", expr->span);
            break;
        }
        emitExpr(chosen, needLValue);
        break;
    }
    default:
        emitUnimplemented("internal error: unhandled expression kind " + std::to_string((int)expr->kind), expr->span);   // #324
        break;
    }
}

void FunctionCodegen::emitIntegerLiteral(const wvmcc::parser::IntegerLiteral& expr) {
    // Honor explicit L/LL suffix in the source — `0ULL`, `1L` etc. must
    // emit as i64.const even though the *value* fits in i32. Otherwise
    // mixed-width comparisons (`acc > ULONG_MAX`) fail validation.
    bool forceLong = false;
    for (char c : expr.raw) {
        if (c == 'l' || c == 'L') { forceLong = true; break; }
    }
    // The literal's type (6.4.4.1) decides its wasm width: a value that fits the
    // 32-bit form of its signedness is `int`/`unsigned int` (i32), otherwise it
    // is a 64-bit type (i64). For unsigned literals the bound is UINT32_MAX, not
    // INT32_MAX — so `4294967295u` is a 32-bit `unsigned int`, not an i64.
    bool fitsI32 = expr.isUnsigned
                       ? (std::uint64_t)expr.value <= 0xFFFFFFFFULL
                       : (expr.value >= std::numeric_limits<int32_t>::min()
                          && expr.value <= std::numeric_limits<int32_t>::max());
    if (!forceLong && fitsI32) {
        emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)expr.value});
    } else {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)expr.value});
    }
}

void FunctionCodegen::emitCharLiteral(const wvmcc::parser::CharLiteral& expr) {
    // #168: a prefixed constant is its whole code unit (wchar_t, char16_t or
    // char32_t), not its low byte.
    if (expr.prefix) {
        emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)expr.wvalue});
        return;
    }
    emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)expr.value});
}

void FunctionCodegen::emitFloatLiteral(const wvmcc::parser::FloatLiteral& expr) {
    if (expr.isFloat) {
        emit(WasmVM::Instr::F32_const{(WasmVM::f32_t)expr.value});
    } else {
        emit(WasmVM::Instr::F64_const{(WasmVM::f64_t)expr.value});
    }
}

void FunctionCodegen::emitIdentifierExpr(const wvmcc::parser::IdentifierExpr& expr, bool needLValue) {
    auto symbolInfo = symbolTable_.lookup(expr.name);
    if (!symbolInfo) {
        // C 6.4.2.2: __func__ behaves as a static char array holding the
        // enclosing function's name. Emit a pointer to an interned string.
        if (!needLValue && expr.name == "__func__" && dataAllocator_) {
            size_t addr = dataAllocator_->internString(currentFunctionName_);
            dataPtrSites_.push_back({instrBuffer_.size(), addr});
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)addr});
            return;
        }
        // #79: a bare function name in value context decays to a
        // function-pointer value (tagged i64 funcref-table slot).
        if (!needLValue) {
            auto funcSym = symbolTable_.lookupFunction(expr.name);
            if (funcSym) {
                emitFuncPtrValue(expr.name);
                return;
            }
        }
        // An enumeration constant referenced in a runtime expression (6.2.1/
        // 6.7.2.2): the parser leaves these as identifiers inside a function
        // body because a local could shadow the name. Symbol lookup just failed,
        // so no local/global/function shadows it — fold to its int value. (An
        // enum constant is never an lvalue, so this only applies in value
        // context.)
        if (!needLValue && moduleCg_) {
            if (auto ev = moduleCg_->lookupEnumConstant(expr.name)) {
                emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)*ev});
                return;
            }
        }
        emitUnimplemented("internal error: use of undeclared identifier '" + expr.name + "'", expr.span);   // #324: Semantic
        return;
    }

    std::visit([this, needLValue](const auto& info) {
        using T = std::decay_t<decltype(info)>;
        if constexpr (std::is_same_v<T, ScalarLocal>) {
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)info.localIndex});
        } else if constexpr (std::is_same_v<T, MemoryLocal>) {
            // Compute shadow-stack address: fp + frameOffset (untagged mem[1]
            // offset). Direct named access (needLValue) consumes this with a
            // static mem[1] load/store.
            if (info.vlaBaseLocal >= 0) {
                // #294: a VLA's address is held in a local.
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)info.vlaBaseLocal});
            } else {
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)info.frameOffset});
                emit(WasmVM::Instr::I64_add{});
            }
            // Arrays decay to a pointer *value* in expression context: leave the
            // base address on the stack AND tag it with the mem[1] nibble so it
            // can be dereferenced through an opaque pointer elsewhere.
            bool isArray = info.type
                && info.type->kind == wvmcc::parser::TypeNode::Kind::Array;
            if (!needLValue && !isArray) {
                emit(typeMap_.makeLoad(info.type, 1));
            } else if (!needLValue && isArray) {
                emitApplyTag(AddrKind::Mem1);
            }
        } else if constexpr (std::is_same_v<T, GlobalScalar>) {
            emit(WasmVM::Instr::Global_get{(WasmVM::index_t)info.globalIndex});
        } else if constexpr (std::is_same_v<T, GlobalMem>) {
            // Static local / file-scope variable: address is in its declared
            // memory (mem[0] by default, or a wvmcc_memidx(N) placement) — a
            // baked const, or global.get for a cross-TU extern import.
            emitGlobalMemAddr(info);
            // Aggregates (arrays/structs/unions) decay to their address in
            // expression context — don't load a scalar out of them.
            bool isAggregate = info.type
                && (info.type->kind == wvmcc::parser::TypeNode::Kind::Array
                    || info.type->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || info.type->kind == wvmcc::parser::TypeNode::Kind::Union);
            if (!needLValue && !isAggregate) {
                emit(typeMap_.makeLoad(info.type, info.memidx));
            } else if (!needLValue && isAggregate) {
                // Decay to a pointer *value*: tag the address with its memidx so
                // an opaque deref elsewhere dispatches to the right memory.
                emitApplyTag(AddrKind::mem(info.memidx));
            }
        } else {
            emitUnimplemented("internal error: unsupported symbol kind for identifier");   // #324
        }
    }, *symbolInfo);
}

// #288: the string literal that initializes the character array `t` (6.7.9p14,
// p15), when `init` is one: the literal itself, `"abc"`, or the literal alone in
// braces with no designator, `{ "abc" }`. The array's element is an integer type
// (not _Bool) of the literal's element size: char for "" and u8"", the 2- or
// 4-byte types for u"", U"" and L"". Otherwise null.
static const wvmcc::parser::StringLiteral*
stringForCharArray(const wvmcc::parser::TypeNodePtr& t, const wvmcc::parser::InitializerPtr& init,
                   const wvmcc::codegen::TypeMap& tm) {
    using namespace wvmcc::parser;
    if (!t || t->kind != TypeNode::Kind::Array || !t->element || !init) return nullptr;
    InitializerPtr i = init;
    if (i->kind == Initializer::Kind::List) {
        if (i->clauses.size() != 1 || !i->clauses[0].designators.empty()) return nullptr;
        i = i->clauses[0].init;
    }
    if (!i || i->kind != Initializer::Kind::Expr || !i->expr || i->expr->kind != Expr::Kind::String)
        return nullptr;
    auto e = t->element;
    while (e && e->kind == TypeNode::Kind::Qualified && e->pointee) e = e->pointee;
    if (!e || e->kind != TypeNode::Kind::Builtin) return nullptr;
    using STS = DeclarationSpecifiers::SimpleTypeSpecifier;
    for (auto s : e->simple)
        if (s == STS::Bool || s == STS::Float || s == STS::Double) return nullptr;
    const auto* sl = static_cast<const StringLiteral*>(i->expr.get());
    return tm.byteSize(e) == (size_t)sl->elemSize ? sl : nullptr;
}

// Build a synthetic integer-literal expression node (used to desugar
// ++/-- into `x = x + 1`). value=1 / raw="1" types as `int` (i32), which
// the binary-op and pointer-arithmetic paths promote as needed.
static wvmcc::parser::ExprPtr makeIntLiteralExpr(std::int64_t v) {
    auto il = wvmcc::parser::make_ast<wvmcc::parser::IntegerLiteral>();
    il->kind = wvmcc::parser::Expr::Kind::Integer;
    il->value = v;
    il->raw = std::to_string(v);
    return il;
}

// Build `lhs <op> rhs` as a BinaryExpr node (op is a plain binary operator
// like "+", "<<"). Shares the operand subtrees by pointer — safe because
// codegen only reads them.
static wvmcc::parser::ExprPtr makeBinaryExpr(const std::string& op,
                                             const wvmcc::parser::ExprPtr& lhs,
                                             const wvmcc::parser::ExprPtr& rhs,
                                             const wvmcc::SourceSpan& span) {
    auto be = wvmcc::parser::make_ast<wvmcc::parser::BinaryExpr>();
    be->kind = wvmcc::parser::Expr::Kind::Binary;
    be->op = op;
    be->lhs = lhs;
    be->rhs = rhs;
    be->span = span;
    return be;
}

void FunctionCodegen::emitBinaryExpr(const wvmcc::parser::BinaryExpr& expr, bool needLValue) {
    using K = wvmcc::parser::Expr::Kind;

    // --- Compound assignment: `lhs OP= rhs`  ==>  `lhs = (lhs OP rhs)` ---
    // Reuses the plain-`=` lvalue machinery and the binary-op (incl. pointer-
    // arithmetic) machinery below. The rewrite names `lhs` twice while
    // 6.5.16.2p3 says it is evaluated once, so materializeLValueOnce() first
    // reduces it to something free to name again (and returns null for a bare
    // identifier, keeping the named-scalar fast paths).
    //
    // #125: this used to rewrite every non-identifier lvalue as `*$cmpd`,
    // which turned a bit-field member into a plain scalar at the storage
    // unit's address — so `s.b += 1` loaded, added to and stored the *whole*
    // unit. It wiped the neighbouring fields, and for any field above the
    // lowest it added to the wrong one. The shared helper rebuilds a member as
    // `$lv->m`, which stays a Member and so still reaches the bit-field
    // read-modify-write path in the assignment emitter.
    {
        static const std::unordered_map<std::string, std::string> kCompound = {
            {"+=", "+"}, {"-=", "-"}, {"*=", "*"}, {"/=", "/"}, {"%=", "%"},
            {"<<=", "<<"}, {">>=", ">>"}, {"&=", "&"}, {"|=", "|"}, {"^=", "^"}};
        auto it = kCompound.find(expr.op);
        if (it != kCompound.end()) {
            auto once = materializeLValueOnce(expr.lhs, expr.span);
            const wvmcc::parser::ExprPtr& target = once ? once : expr.lhs;
            auto inner = makeBinaryExpr(it->second, target, expr.rhs, expr.span);
            auto assign = makeBinaryExpr("=", target, inner, expr.span);
            emitBinaryExpr(static_cast<const wvmcc::parser::BinaryExpr&>(*assign));
            if (once) symbolTable_.popScope();
            return;
        }
    }

    // --- Comma operator (6.5.17): evaluate the left operand as a void
    // expression (discarding its value), then yield the right operand. ---
    // The right operand is emitted in the caller's context: an aggregate
    // consumer asks for its address, and that request has to reach the
    // operand — dropping it here made `c = (t, b)` copy from a value instead
    // of an address (#138).
    if (expr.op == ",") {
        emitExpr(expr.lhs, false);
        if (exprLeavesValue(expr.lhs)) emit(WasmVM::Instr::Drop{});
        emitExpr(expr.rhs, needLValue);
        return;
    }

    // --- Assignment ---
    if (expr.op == "=") {
        // Aggregate assignment (`s1 = s2`, struct/union/array): both operands
        // are lvalues with addresses; copy the object bytewise. A scalar store
        // would move only one Wasm value (8 bytes) and could read/write past the
        // object — overflowing a smaller aggregate (the i64-store-of-a-4-byte-
        // struct trap).
        {
            auto lhsAggType = getExprTypeNode(expr.lhs);
            bool lhsIsAggregate = lhsAggType
                && (lhsAggType->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || lhsAggType->kind == wvmcc::parser::TypeNode::Kind::Union
                    || lhsAggType->kind == wvmcc::parser::TypeNode::Kind::Array);
            if (lhsIsAggregate) {
                const CopySide src = emitCopySide(expr.rhs);
                const CopySide dst = emitCopySide(expr.lhs);
                emitAggregateCopy(dst, src, typeMap_.byteSize(lhsAggType));
                // The assignment expression yields the lvalue object; leave its
                // (tagged) address on the stack for any further use.
                pushCopySidePointer(dst);
                return;
            }
        }

        // Bit-field assignment: read-modify-write the storage unit so only the
        // field's bits change. The new value is normalized (_Bool → 0/1),
        // truncated to the field width, shifted into place, OR'd into the unit
        // with the field's old bits cleared (6.7.2.1p10,p11).
        if (expr.lhs && expr.lhs->kind == K::Member) {
            const auto& me = static_cast<const wvmcc::parser::MemberExpr&>(*expr.lhs);
            auto bt = getExprTypeNode(me.base);
            if (me.isArrow && bt && bt->kind == wvmcc::parser::TypeNode::Kind::Pointer)
                bt = bt->pointee;
            auto bi = bt ? typeMap_.getFieldBitInfo(bt, me.member)
                         : wvmcc::codegen::BitFieldInfo{};
            if (bi.isBitfield) {
                auto fieldType = typeMap_.getFieldType(bt, me.member);
                bool isI64 = typeMap_.toWasmType(fieldType) == WasmVM::ValueType::i64;
                AddrKind k = addressKind(expr.lhs.get());
                const bool dyn = k.kind == AddrKind::KDynamic;
                int addrTmp = -1;
                DynAddr dynAddr;
                if (dyn) {
                    dynAddr = emitDynamicAddress(expr.lhs);   // #341
                } else {
                    addrTmp = allocRawLocal(WasmVM::ValueType::i64);
                    emitExpr(expr.lhs, /*needLValue=*/true);   // storage-unit address
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)addrTmp});
                }
                auto loadUnit = [&] {
                    if (dyn) { emitDynLoad(dynAddr, fieldType); return; }
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrTmp});
                    emitAccessLoad(k, fieldType);
                };

                // Masked field value (normalized, truncated to width) → fieldTmp.
                int fieldTmp = allocRawLocal(isI64 ? WasmVM::ValueType::i64 : WasmVM::ValueType::i32);
                emitExpr(expr.rhs, false);
                // #233: a _Bool field gets 0/1 from the value itself.
                emitScalarConversion(this, typeMap_, getExprType(expr.rhs), fieldType,
                                     typeMap_.toWasmType(fieldType),
                                     typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs)));
                unsigned w = bi.bitWidth;
                if (isI64) {
                    unsigned long long mask = (w < 64) ? (((unsigned long long)1 << w) - 1) : ~0ull;
                    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)mask});
                    emit(WasmVM::Instr::I64_and{});
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)fieldTmp});
                    // newUnit = (old & ~(mask<<off)) | (field << off)
                    loadUnit();
                    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)~(mask << bi.bitOffset)});
                    emit(WasmVM::Instr::I64_and{});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)fieldTmp});
                    if (bi.bitOffset) { emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)bi.bitOffset}); emit(WasmVM::Instr::I64_shl{}); }
                    emit(WasmVM::Instr::I64_or{});
                } else {
                    unsigned mask = (w < 32) ? ((1u << w) - 1u) : ~0u;
                    emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)mask});
                    emit(WasmVM::Instr::I32_and{});
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)fieldTmp});
                    loadUnit();
                    emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)~(mask << bi.bitOffset)});
                    emit(WasmVM::Instr::I32_and{});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)fieldTmp});
                    if (bi.bitOffset) { emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)bi.bitOffset}); emit(WasmVM::Instr::I32_shl{}); }
                    emit(WasmVM::Instr::I32_or{});
                }
                // newUnit is on the stack; store it back through addrTmp. Stage
                // it in a temp so the store sees [addr, value] in order.
                int unitTmp = allocRawLocal(isI64 ? WasmVM::ValueType::i64 : WasmVM::ValueType::i32);
                emit(WasmVM::Instr::Local_set{(WasmVM::index_t)unitTmp});
                if (dyn) {
                    emitDynStore(dynAddr, fieldType, unitTmp);
                } else {
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrTmp});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)unitTmp});
                    emitAccessStore(k, fieldType);
                }
                // Assignment value: the stored field value.
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)fieldTmp});
                return;
            }
        }
        // ScalarLocal: value → local.tee (sets local, leaves value on stack)
        if (expr.lhs && expr.lhs->kind == K::Ident) {
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*expr.lhs);
            auto sym = symbolTable_.lookup(id.name);
            if (sym) {
                if (auto* sl = std::get_if<ScalarLocal>(&*sym)) {
                    emitExpr(expr.rhs, false);
                    auto rhsVt = getExprType(expr.rhs);
                    auto lhsVt = sl->type ? typeMap_.toWasmType(sl->type)
                                          : WasmVM::ValueType::i32;
                    emitAssignmentConversion(sl->type, rhsVt, lhsVt,
                                             typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs)));
                    emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)sl->localIndex});
                    return;
                }
                if (auto* ml = std::get_if<MemoryLocal>(&*sym)) {
                    // Struct/union assignment from a struct rvalue (e.g. a
                    // struct-returning call): the RHS yields an *address*, so
                    // copy its bytes rather than scalar-storing the address.
                    // Mirrors the aggregate copy-initialization path.
                    if (ml->type
                        && (ml->type->kind == wvmcc::parser::TypeNode::Kind::Struct
                            || ml->type->kind == wvmcc::parser::TypeNode::Kind::Union)) {
                        const CopySide src = emitCopySide(expr.rhs);
                        int dstAddr = allocRawLocal(WasmVM::ValueType::i64);
                        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)ml->frameOffset});
                        emit(WasmVM::Instr::I64_add{});
                        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)dstAddr});
                        CopySide dst{AddrKind::Mem1};
                        dst.local = dstAddr;
                        emitAggregateCopy(dst, src, typeMap_.byteSize(ml->type));
                        // Result of the assignment is the destination object;
                        // leave its address (struct rvalues are addresses here).
                        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)dstAddr});
                        return;
                    }
                    auto rhsWasmType = getExprType(expr.rhs);
                    auto mlVt = ml->type ? typeMap_.toWasmType(ml->type)
                                         : WasmVM::ValueType::i32;
                    // #121: same defect as the GlobalMem branch below, one
                    // symptom worse — this path converted the rhs not at all,
                    // so an address-taken `long n; n = 3;` stored a raw i32
                    // through an i64.store and the module failed validation.
                    int tempIdx = allocRawLocal(mlVt);
                    emitExpr(expr.rhs, false);
                    emitAssignmentConversion(ml->type, rhsWasmType, mlVt,
                                             typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs)));
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)tempIdx});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)ml->frameOffset});
                    emit(WasmVM::Instr::I64_add{});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
                    emit(typeMap_.makeStore(ml->type, 1));
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
                    return;
                }
                if (auto* gm = std::get_if<GlobalMem>(&*sym)) {
                    // Static local / file-scope variable: address is in its
                    // declared memory (mem[0], or a wvmcc_memidx(N) placement).
                    auto rhsWasmType = getExprType(expr.rhs);
                    auto gmVt = gm->type ? typeMap_.toWasmType(gm->type)
                                         : WasmVM::ValueType::i32;
                    // #121: the staging local holds the value *after* the
                    // 6.5.16.1 conversion to the object's type, so it must be
                    // typed by the object, not by the rhs. Typing it from the
                    // rhs made `static long n; n = 3;` emit an i64 value into
                    // an i32 local, and the module failed its own validation.
                    int tempIdx = allocRawLocal(gmVt);
                    emitExpr(expr.rhs, false);
                    emitAssignmentConversion(gm->type, rhsWasmType, gmVt,
                                             typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs)));
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)tempIdx});
                    emitGlobalMemAddr(*gm);
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
                    emit(typeMap_.makeStore(gm->type, gm->memidx));
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
                    return;
                }
                if (auto* gs = std::get_if<GlobalScalar>(&*sym)) {
                    // File-scope/runtime Wasm global (e.g. __stack_pointer).
                    auto rhsWasmType = getExprType(expr.rhs);
                    auto gsVt = gs->type ? typeMap_.toWasmType(gs->type)
                                         : WasmVM::ValueType::i64;
                    emitExpr(expr.rhs, false);
                    emitScalarConversion(this, typeMap_, rhsWasmType, gs->type, gsVt,
                                         typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs)));
                    // Leave the value on the stack as the assignment result:
                    // tee into the global via a temp.
                    int tempIdx = allocRawLocal(gsVt);
                    emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)tempIdx});
                    emit(WasmVM::Instr::Global_set{(WasmVM::index_t)gs->globalIndex});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
                    return;
                }
            }
        }

        // General lvalue assignment (pointer dereference, member access, array index)
        // Convert the rhs to the lvalue's type up front so the store sees the
        // right Wasm type (e.g. storing the literal 0 — i32 — into an i64
        // pointer/size_t field) and the assignment's value has the lvalue type.
        auto lhsTypeNode = getExprTypeNode(expr.lhs);
        auto rhsWasmType = getExprType(expr.rhs);
        auto lhsWasmType = lhsTypeNode ? typeMap_.toWasmType(lhsTypeNode) : rhsWasmType;
        int tempIdx = allocRawLocal(lhsWasmType);
        emitExpr(expr.rhs, false);
        emitAssignmentConversion(lhsTypeNode, rhsWasmType, lhsWasmType,
                                 typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs)));
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)tempIdx});

        // A named-object lvalue resolves to a static memory and an untagged
        // frame/static address; a pointer-rooted lvalue is Dynamic and
        // dispatches on the tag of its root pointer (#341).
        AddrKind k = expr.lhs ? addressKind(expr.lhs.get()) : AddrKind::Mem1;
        if (k.kind == AddrKind::KDynamic) {
            emitDynStore(emitDynamicAddress(expr.lhs), lhsTypeNode, tempIdx);
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
            return;
        }
        emitExpr(expr.lhs, true);  // push lhs address
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
        if (k.kind != AddrKind::KStatic) {
            emitAccessStore(k, lhsTypeNode);
        } else {
            emit(typeMap_.makeStore(lhsTypeNode, k.memidx));
        }
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tempIdx});
        return;
    }

    // --- Short-circuit logical operators ---
    // `lhs && rhs`: if lhs == 0 → 0; else (rhs != 0).
    // `lhs || rhs`: if lhs != 0 → 1; else (rhs != 0).
    // A typed-result `if` yields the 0/1 result directly. (It used to write into
    // a result local instead, because the interpreter mishandled a typed-result
    // block sitting above other operands, such as the already-pushed earlier
    // arguments of an enclosing call in `f(9, a && b)` — #120. WasmVM fixed that
    // in v1.5, which wvmcc now requires, and a probe on both interpreters
    // confirmed it before this was restored.)
    if ((expr.op == "&&" || expr.op == "||") && moduleCg_) {
        const bool isAnd = (expr.op == "&&");
        WasmVM::FuncType blockType;
        blockType.results.push_back(WasmVM::ValueType::i32);
        const WasmVM::index_t resultBlock = moduleCg_->internFuncType(blockType);

        // An operand whose emitted value is already i32 0/1 needs no
        // `i32.const 0; i32.ne` (#347): a comparison ends in an eq/ne/lt/...
        // instruction, `!` in an eqz or a float eq against 0, and a nested
        // `&&` / `||` in this same `if` whose arms push 0, 1 or a normalized
        // operand. Anything else (casts to _Bool, calls, loads, `?:`, `,`)
        // keeps the normalization.
        auto yieldsBool = [](const wvmcc::parser::ExprPtr& e) {
            using K = wvmcc::parser::Expr::Kind;
            if (!e) return false;
            if (e->kind == K::Binary) {
                const auto& op = static_cast<const wvmcc::parser::BinaryExpr&>(*e).op;
                return op == "==" || op == "!=" || op == "<" || op == ">"
                    || op == "<=" || op == ">=" || op == "&&" || op == "||";
            }
            if (e->kind == K::Unary)
                return static_cast<const wvmcc::parser::UnaryExpr&>(*e).op == "!";
            return false;
        };

        // Push the operand and normalize it to i32 0/1.
        auto pushNormalized = [&](const wvmcc::parser::ExprPtr& e) {
            emitExpr(e, false);
            auto vt = getExprType(e);
            if (vt == WasmVM::ValueType::i64) {
                emit(WasmVM::Instr::I64_const{0});
                emit(WasmVM::Instr::I64_ne{});
            } else if (vt == WasmVM::ValueType::f32) {
                emit(WasmVM::Instr::F32_const{0.0f});
                emit(WasmVM::Instr::F32_ne{});
            } else if (vt == WasmVM::ValueType::f64) {
                emit(WasmVM::Instr::F64_const{0.0});
                emit(WasmVM::Instr::F64_ne{});
            } else if (!yieldsBool(e)) {
                // i32 already; squash to 0/1.
                emit(WasmVM::Instr::I32_const{0});
                emit(WasmVM::Instr::I32_ne{});
            }
        };

        pushNormalized(expr.lhs);
        emit(WasmVM::Instr::If{resultBlock});
        if (isAnd) {
            // lhs true → evaluate rhs, normalize.
            pushNormalized(expr.rhs);
        } else {
            // lhs true → result is 1 (short circuit).
            emit(WasmVM::Instr::I32_const{1});
        }
        emit(WasmVM::Instr::Else{});
        if (isAnd) {
            // lhs false → result is 0.
            emit(WasmVM::Instr::I32_const{0});
        } else {
            // lhs false → evaluate rhs, normalize.
            pushNormalized(expr.rhs);
        }
        emit(WasmVM::Instr::End{});
        return;
    }

    // --- Pointer arithmetic (+/-) ---
    // A pointer or an array (which decays to a pointer to its element) may be
    // an operand. `ptr + int` and `int + ptr` are both valid; the integer side
    // is scaled by the pointee size. (`ptr - ptr` is a different case left to
    // the default path.)
    auto lhsTypeNode = getExprTypeNode(expr.lhs);
    auto rhsTypeNode = getExprTypeNode(expr.rhs);
    auto pointeeType = [](const wvmcc::parser::TypeNodePtr& t) -> wvmcc::parser::TypeNodePtr {
        if (!t) return nullptr;
        if (t->kind == wvmcc::parser::TypeNode::Kind::Pointer) return t->pointee;
        if (t->kind == wvmcc::parser::TypeNode::Kind::Array)   return t->element;
        return nullptr;
    };
    bool lhsPtrLike = lhsTypeNode && (lhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Pointer
                                      || lhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Array);
    bool rhsPtrLike = rhsTypeNode && (rhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Pointer
                                      || rhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Array);

    if ((expr.op == "+" || expr.op == "-") && (lhsPtrLike != rhsPtrLike)) {
        const auto& ptrExpr  = lhsPtrLike ? expr.lhs : expr.rhs;
        const auto& intExpr  = lhsPtrLike ? expr.rhs : expr.lhs;
        auto ptrType         = lhsPtrLike ? lhsTypeNode : rhsTypeNode;
        // #295: a pointer to a VLA moves by the VLA's run-time size.
        const bool vlaStride = isVlaType(pointeeType(ptrType));
        size_t pointeeSize = 1;
        if (auto pt = pointeeType(ptrType); pt && !vlaStride) { size_t s = typeMap_.byteSize(pt); if (s) pointeeSize = s; }
        emitExpr(ptrExpr, false);                       // base address (i64)
        emitExpr(intExpr, false);                       // index
        if (getExprType(intExpr) == WasmVM::ValueType::i32) {
            emit(WasmVM::Instr::I64_extend_i32_s{});
        }
        if (vlaStride) {
            emitTypeSize(pointeeType(ptrType));
            emit(WasmVM::Instr::I64_mul{});
        } else if (pointeeSize > 1) {
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)pointeeSize});
            emit(WasmVM::Instr::I64_mul{});
        }
        if (expr.op == "+") emit(WasmVM::Instr::I64_add{});
        else                 emit(WasmVM::Instr::I64_sub{});
        return;
    }

    // --- Pointer difference `ptr - ptr` (6.5.6p9) ---
    // The result is the number of array *elements* between the two pointers, of
    // type ptrdiff_t (i64). Both operands address the same object, so their tag
    // nibbles are identical and cancel under i64.sub, leaving the raw byte
    // difference; divide by the element size to recover the element count.
    if (expr.op == "-" && lhsPtrLike && rhsPtrLike) {
        // #295: pointers to a VLA are divided by the VLA's run-time size.
        const bool vlaStride = isVlaType(pointeeType(lhsTypeNode));
        size_t pointeeSize = 1;
        if (auto pt = pointeeType(lhsTypeNode); pt && !vlaStride) { size_t s = typeMap_.byteSize(pt); if (s) pointeeSize = s; }
        emitExpr(expr.lhs, false);                      // tagged addr (i64)
        emitExpr(expr.rhs, false);                      // tagged addr (i64)
        emit(WasmVM::Instr::I64_sub{});                 // byte difference (tags cancel)
        if (vlaStride) {
            emitTypeSize(pointeeType(lhsTypeNode));
            emit(WasmVM::Instr::I64_div_s{});           // signed: ptrdiff_t
        } else if (pointeeSize > 1) {
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)pointeeSize});
            emit(WasmVM::Instr::I64_div_s{});           // signed: ptrdiff_t
        }
        return;
    }

    // --- Normal binary ops ---
    // Compute the common arithmetic type (usual arithmetic conversions) and
    // promote both operands to it before dispatching. Float operands route to
    // F32/F64 instructions; bitwise/shift ops stay int-only.
    auto lhsValueType = getExprType(expr.lhs);
    auto rhsValueType = getExprType(expr.rhs);
    bool isShift = (expr.op == "<<" || expr.op == ">>");
    bool isBitwise = (expr.op == "&" || expr.op == "|" || expr.op == "^" || isShift);
    // A shift's operands are promoted separately and the result has the
    // promoted left operand's type (6.5.7p3), so the count is converted to the
    // left operand's width rather than both widening to the wider one (#316).
    auto commonType = isShift ? lhsValueType
        : isBitwise
        ? (lhsValueType == WasmVM::ValueType::i64 || rhsValueType == WasmVM::ValueType::i64
              ? WasmVM::ValueType::i64
              : WasmVM::ValueType::i32)
        : arithCommonType(lhsValueType, rhsValueType);

    // Signedness for the operations that differ by it (division, remainder,
    // ordered comparison, right shift). Per the usual arithmetic conversions
    // (6.3.1.8), an operand pair is treated as unsigned when either operand is
    // unsigned; a right shift looks only at the (left) value being shifted.
    bool lhsUnsigned = typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.lhs));
    bool rhsUnsigned = typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.rhs));
    // The operation's signedness is that of the *common* type, not "either
    // operand is unsigned" (6.3.1.8p1). When the common type is i64-wide, an
    // i32-wide unsigned operand (e.g. `unsigned int`) is fully representable in
    // the signed 64-bit type, so it does NOT force an unsigned operation; only
    // an i64-wide unsigned operand (`unsigned long`) does. At i32 width an
    // unsigned operand makes the result unsigned only if it is still unsigned
    // after the integer promotions: `unsigned char`, `unsigned short`,
    // `char16_t` and `_Bool` promote to `int` (6.3.1.1p2), so `uc > -1` is a
    // signed comparison (#316).
    bool opUnsigned = (commonType == WasmVM::ValueType::i64)
        ? ((lhsUnsigned && lhsValueType == WasmVM::ValueType::i64)
           || (rhsUnsigned && rhsValueType == WasmVM::ValueType::i64))
        : ((lhsUnsigned && typeMap_.byteSize(lhsTypeNode) >= 4 && !isIntPromotedBitfield(expr.lhs))
           || (rhsUnsigned && typeMap_.byteSize(rhsTypeNode) >= 4 && !isIntPromotedBitfield(expr.rhs)));
    // Pick the unsigned or signed form of an instruction by a signedness flag.
    auto emitSU = [&](bool uns, auto unsignedInstr, auto signedInstr) {
        if (uns) emit(unsignedInstr); else emit(signedInstr);
    };

    emitExpr(expr.lhs, false);
    emitConvert(this, lhsValueType, commonType, lhsUnsigned);
    emitExpr(expr.rhs, false);
    emitConvert(this, rhsValueType, commonType, rhsUnsigned);

    using VT = WasmVM::ValueType;
    if (expr.op == "+") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_add{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_add{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_add{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_add{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "-") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_sub{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_sub{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_sub{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_sub{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "*") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_mul{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_mul{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_mul{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_mul{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "/") {
        if (commonType == VT::i32) emitSU(opUnsigned, WasmVM::Instr::I32_div_u{}, WasmVM::Instr::I32_div_s{});
        else if (commonType == VT::i64) emitSU(opUnsigned, WasmVM::Instr::I64_div_u{}, WasmVM::Instr::I64_div_s{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_div{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_div{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "%") {
        // C: % is integer-only; floats are a constraint violation.
        if (commonType == VT::i32) emitSU(opUnsigned, WasmVM::Instr::I32_rem_u{}, WasmVM::Instr::I32_rem_s{});
        else if (commonType == VT::i64) emitSU(opUnsigned, WasmVM::Instr::I64_rem_u{}, WasmVM::Instr::I64_rem_s{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);
    } else if (expr.op == "==") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_eq{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_eq{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_eq{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_eq{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "!=") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_ne{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_ne{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_ne{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_ne{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "<") {
        if (commonType == VT::i32) emitSU(opUnsigned, WasmVM::Instr::I32_lt_u{}, WasmVM::Instr::I32_lt_s{});
        else if (commonType == VT::i64) emitSU(opUnsigned, WasmVM::Instr::I64_lt_u{}, WasmVM::Instr::I64_lt_s{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_lt{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_lt{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == ">") {
        if (commonType == VT::i32) emitSU(opUnsigned, WasmVM::Instr::I32_gt_u{}, WasmVM::Instr::I32_gt_s{});
        else if (commonType == VT::i64) emitSU(opUnsigned, WasmVM::Instr::I64_gt_u{}, WasmVM::Instr::I64_gt_s{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_gt{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_gt{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "<=") {
        if (commonType == VT::i32) emitSU(opUnsigned, WasmVM::Instr::I32_le_u{}, WasmVM::Instr::I32_le_s{});
        else if (commonType == VT::i64) emitSU(opUnsigned, WasmVM::Instr::I64_le_u{}, WasmVM::Instr::I64_le_s{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_le{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_le{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == ">=") {
        if (commonType == VT::i32) emitSU(opUnsigned, WasmVM::Instr::I32_ge_u{}, WasmVM::Instr::I32_ge_s{});
        else if (commonType == VT::i64) emitSU(opUnsigned, WasmVM::Instr::I64_ge_u{}, WasmVM::Instr::I64_ge_s{});
        else if (commonType == VT::f32) emit(WasmVM::Instr::F32_ge{});
        else if (commonType == VT::f64) emit(WasmVM::Instr::F64_ge{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);   // #324: Semantic
    } else if (expr.op == "&") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_and{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_and{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);
    } else if (expr.op == "|") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_or{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_or{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);
    } else if (expr.op == "^") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_xor{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_xor{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);
    } else if (expr.op == "<<") {
        if (commonType == VT::i32) emit(WasmVM::Instr::I32_shl{});
        else if (commonType == VT::i64) emit(WasmVM::Instr::I64_shl{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);
    } else if (expr.op == ">>") {
        // Right shift uses the signedness of the value being shifted (the left
        // operand): logical for unsigned, arithmetic for signed.
        if (commonType == VT::i32) emitSU(lhsUnsigned, WasmVM::Instr::I32_shr_u{}, WasmVM::Instr::I32_shr_s{});
        else if (commonType == VT::i64) emitSU(lhsUnsigned, WasmVM::Instr::I64_shr_u{}, WasmVM::Instr::I64_shr_s{});
        else emitUnimplemented("internal error: unsupported operand type for binary operator '" + expr.op + "'", expr.span);
    } else {
        emitUnimplemented("internal error: unhandled binary operator '" + expr.op + "'", expr.span);   // #324
    }
}

void FunctionCodegen::emitUnaryExpr(const wvmcc::parser::UnaryExpr& expr, bool needLValue) {
    // Address-of: emit the inner expression as an lvalue (leaves i64 address on stack)
    if (expr.op == "&") {
        // #79: &funcname produces a function-pointer value (tagged i64
        // funcref-table slot), identical to the bare-name decay.
        if (expr.rhs && expr.rhs->kind == wvmcc::parser::Expr::Kind::Ident) {
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*expr.rhs);
            auto funcSym = symbolTable_.lookupFunction(id.name);
            if (funcSym) {
                emitFuncPtrValue(id.name);
                return;
            }
        }
        // &lvalue yields a pointer *value*: take the (untagged) lvalue address
        // and tag it with the object's memidx. For a pointer-rooted lvalue
        // (&*p, &p->m, &p[i]) the address already carries p's tag and the kind
        // is Dynamic, so emitApplyTag is a no-op.
        emitExpr(expr.rhs, true);
        emitApplyTag(addressKind(expr.rhs.get()));
        return;
    }

    // Dereference: emit the pointer value, then load the pointee. The pointer
    // carries its memidx in the high nibble, so dispatch on the tag.
    if (expr.op == "*") {
        // In a value context the operand is emitted below, once it is known
        // whether this is a load (#341: a Dynamic load starts from the root).
        if (needLValue) emitExpr(expr.rhs, false);
        if (!needLValue) {
            auto rhsTypeNode = getExprTypeNode(expr.rhs);
            wvmcc::parser::TypeNodePtr pointeeType;
            if (rhsTypeNode && rhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Pointer)
                pointeeType = rhsTypeNode->pointee;
            // The operand may itself be an array — `**p` where `p` points to an
            // array. The inner array decayed to a pointer to its element, so
            // that element is what this `*` loads (#136). Without this the
            // pointee is unknown and the load defaults to a 4-byte i32: a
            // narrow element read its neighbours' bytes, and a wider one put
            // the wrong type on the stack and failed validation.
            else if (rhsTypeNode && rhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Array)
                pointeeType = rhsTypeNode->element;
            // An array pointee has nothing to load: in a value context the array
            // decays to a pointer to its first element (6.3.2.1p3), and that is
            // the address already on the stack — the same address, since the
            // first element starts where the array does. Loading here handed the
            // callee the array's first *element* as if it were an address (#134).
            // A named array takes the matching path in emitIdentifierExpr.
            //
            // A function pointee likewise: `*fp` is a function designator, and
            // in a value context that converts straight back to a pointer to
            // the function (6.3.2.1p4) — the tagged table slot already on the
            // stack. Loading through it read memory at "slot number" and made
            // `(*fp)()` call slot 0 whatever `fp` held (#143); with a single
            // function pointer in the program that was the right slot by luck.
            // And `**fp`: the operand is itself a function designator, so
            // the conversion applies again and again yields the same slot.
            const bool operandIsFunction =
                rhsTypeNode && rhsTypeNode->kind == wvmcc::parser::TypeNode::Kind::Function;
            const bool decaysToItsOwnAddress =
                operandIsFunction ||
                (pointeeType &&
                 (pointeeType->kind == wvmcc::parser::TypeNode::Kind::Array
                  || pointeeType->kind == wvmcc::parser::TypeNode::Kind::Function));
            const AddrKind k = addressKind(&expr);
            if (decaysToItsOwnAddress) {
                emitExpr(expr.rhs, false);
            } else if (k.kind == AddrKind::KDynamic && pointeeType) {
                emitDynLoad(dynAddressOf(expr), pointeeType);
            } else {
                emitExpr(expr.rhs, false);
                emitAccessLoad(k, pointeeType);
            }
        }
        return;
    }

    // Prefix ++/-- : `++x` ==> `x = x + 1`, `--x` ==> `x = x - 1`. Yields the
    // new value (the `=` path leaves the assigned value on the stack). The
    // rewrite names the operand twice, so its address is computed once up
    // front and both mentions go through that (#124).
    if (expr.op == "++" || expr.op == "--") {
        auto once = materializeLValueOnce(expr.rhs, expr.span);
        const wvmcc::parser::ExprPtr& target = once ? once : expr.rhs;
        auto add = makeBinaryExpr(expr.op == "++" ? "+" : "-",
                                  target, makeIntLiteralExpr(1), expr.span);
        auto assign = makeBinaryExpr("=", target, add, expr.span);
        emitBinaryExpr(static_cast<const wvmcc::parser::BinaryExpr&>(*assign));
        if (once) symbolTable_.popScope();
        return;
    }

    emitExpr(expr.rhs, false);

    auto exprType = getExprType(expr.rhs);

    if (expr.op == "-") {
        // two's complement negation: ~x + 1
        if (exprType == WasmVM::ValueType::i32) {
            emit(WasmVM::Instr::I32_const{-1});
            emit(WasmVM::Instr::I32_xor{});
            emit(WasmVM::Instr::I32_const{1});
            emit(WasmVM::Instr::I32_add{});
        } else if (exprType == WasmVM::ValueType::i64) {
            emit(WasmVM::Instr::I64_const{-1});
            emit(WasmVM::Instr::I64_xor{});
            emit(WasmVM::Instr::I64_const{1});
            emit(WasmVM::Instr::I64_add{});
        } else if (exprType == WasmVM::ValueType::f32) {
            emit(WasmVM::Instr::F32_neg{});
        } else if (exprType == WasmVM::ValueType::f64) {
            emit(WasmVM::Instr::F64_neg{});
        } else {
            emitUnimplemented("internal error: unsupported operand type for unary '-'", expr.span);   // #324: Semantic
        }
    } else if (expr.op == "~") {
        // bitwise NOT: x ^ -1
        if (exprType == WasmVM::ValueType::i32) {
            emit(WasmVM::Instr::I32_const{-1});
            emit(WasmVM::Instr::I32_xor{});
        } else if (exprType == WasmVM::ValueType::i64) {
            emit(WasmVM::Instr::I64_const{-1});
            emit(WasmVM::Instr::I64_xor{});
        } else {
            emitUnimplemented("internal error: unsupported operand type for unary '~'", expr.span);   // #324: Semantic
        }
    } else if (expr.op == "!") {
        // `!E` yields int 1 if E compares equal to 0, else 0 (6.5.3.3p5).
        if (exprType == WasmVM::ValueType::i32) {
            emit(WasmVM::Instr::I32_eqz{});
        } else if (exprType == WasmVM::ValueType::i64) {
            emit(WasmVM::Instr::I64_eqz{});
        } else if (exprType == WasmVM::ValueType::f32) {
            // f32 has no eqz: compare against 0.0; result is i32.
            emit(WasmVM::Instr::F32_const{0.0f});
            emit(WasmVM::Instr::F32_eq{});
        } else if (exprType == WasmVM::ValueType::f64) {
            emit(WasmVM::Instr::F64_const{0.0});
            emit(WasmVM::Instr::F64_eq{});
        } else {
            emitUnimplemented("internal error: unsupported operand type for unary '!'", expr.span);   // #324: Semantic
        }
    } else if (expr.op == "+") {
        // no-op
    } else {
        emitUnimplemented("internal error: unhandled unary operator '" + expr.op + "'", expr.span);   // #324
    }
}

// 6.5.2.4p2 / 6.5.3.1p2 / 6.5.16.2p3: an operand that is both read and written
// must be evaluated only ONCE. `++`/`--` desugar to `E = E op 1`, which names E
// twice, so any side effect in E's *address* subexpression happened again --
// and when the two evaluations disagreed (`a[next()]++`) the read and the write
// landed on different objects.
//
// Rewrite E into an equivalent lvalue whose address has already been computed,
// once, into a temporary pointer, so naming it again is free. A bare identifier
// needs nothing and returns null. A member access is rebuilt as `$lv->m` rather
// than `*$lv`, keeping it a Member so a bit-field operand still reaches the
// read-modify-write path in the assignment emitter.
//
// The caller must symbolTable_.popScope() once it is done with the result.
//
// Shared by `++`/`--` and by compound assignment (6.5.16.2p3), which have the
// same one-evaluation requirement and the same bit-field hazard.
wvmcc::parser::ExprPtr FunctionCodegen::materializeLValueOnce(
        const wvmcc::parser::ExprPtr& lvalue, const wvmcc::SourceSpan& span) {
    using K = wvmcc::parser::Expr::Kind;
    if (!lvalue || lvalue->kind == K::Ident) return nullptr;

    // The pointer type the temporary carries, and the code that leaves the
    // pointer value on the stack.
    wvmcc::parser::TypeNodePtr ptrType;
    const wvmcc::parser::MemberExpr* me = nullptr;
    if (lvalue->kind == K::Member) {
        me = static_cast<const wvmcc::parser::MemberExpr*>(lvalue.get());
    }

    // #341: a Dynamic pointer is cached as its (root, offset), so the rebuilt
    // access still dispatches on the root's tag. The pointer value itself is
    // cached too, for any use that names the temporary as a plain pointer.
    int ptrTmp = allocRawLocal(WasmVM::ValueType::i64);
    bool split = false;
    DynAddr splitAddr;
    if (me && me->isArrow) {
        // The base is already a (tagged) pointer value: evaluate it once.
        ptrType = getExprTypeNode(me->base);
        if (addressKind(lvalue.get()).kind == AddrKind::KDynamic) {
            splitAddr = emitPointerRoot(me->base);
            split = true;
        } else {
            emitExpr(me->base, /*needLValue=*/false);
        }
    } else if (me) {
        // `obj.m`: take the containing object's address once.
        auto objType = getExprTypeNode(me->base);
        auto p = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        p->kind = wvmcc::parser::TypeNode::Kind::Pointer;
        p->pointee = objType;
        ptrType = p;
        AddrKind k = addressKind(me->base.get());
        if (k.kind == AddrKind::KDynamic) {
            splitAddr = emitDynamicAddress(me->base);
            split = true;
        } else {
            emitExpr(me->base, /*needLValue=*/true);
            emitApplyTag(k);
        }
    } else {
        auto p = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        p->kind = wvmcc::parser::TypeNode::Kind::Pointer;
        p->pointee = getExprTypeNode(lvalue);
        ptrType = p;
        AddrKind k = addressKind(lvalue.get());
        if (k.kind == AddrKind::KDynamic) {
            splitAddr = emitDynamicAddress(lvalue);
            split = true;
        } else {
            emitExpr(lvalue, /*needLValue=*/true);
            emitApplyTag(k);
        }
    }
    if (split) pushDynPointer(splitAddr);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)ptrTmp});

    std::string synthName = "$lv." + std::to_string(ptrTmp);
    if (split) splitPointers_[synthName] = splitAddr;
    else splitPointers_.erase(synthName);
    symbolTable_.pushScope();
    symbolTable_.define(synthName, ScalarLocal{ptrType, false, ptrTmp});
    auto synthId = wvmcc::parser::make_ast<wvmcc::parser::IdentifierExpr>();
    synthId->kind = K::Ident;
    synthId->name = synthName;
    synthId->span = span;

    if (me) {
        auto rebuilt = wvmcc::parser::make_ast<wvmcc::parser::MemberExpr>();
        rebuilt->kind = K::Member;
        rebuilt->base = synthId;
        rebuilt->member = me->member;
        rebuilt->isArrow = true;
        rebuilt->span = span;
        return rebuilt;
    }
    auto deref = wvmcc::parser::make_ast<wvmcc::parser::UnaryExpr>();
    deref->kind = K::Unary;
    deref->op = "*";
    deref->rhs = synthId;
    deref->span = span;
    return deref;
}

void FunctionCodegen::emitPostfixUnaryExpr(const wvmcc::parser::PostfixUnaryExpr& expr,
                                           bool /*needLValue*/) {
    // `x++` ==> evaluate old value into a temp, then `x = x + 1`, then yield
    // the old value. Naming the operand three times over is only safe once its
    // address subexpression has been evaluated away (#124), which is what
    // materializeLValueOnce does; what is left re-reads the same object through
    // a cached pointer. Result is always an rvalue.
    using PUOp = wvmcc::parser::PostfixUnaryExpr::Op;
    auto baseVt = getExprType(expr.base);

    auto once = materializeLValueOnce(expr.base, expr.span);
    const wvmcc::parser::ExprPtr& target = once ? once : expr.base;

    emitExpr(target, false);                    // old value on stack
    int tmp = allocRawLocal(baseVt);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)tmp});

    auto add = makeBinaryExpr(expr.op == PUOp::Inc ? "+" : "-",
                              target, makeIntLiteralExpr(1), expr.span);
    auto assign = makeBinaryExpr("=", target, add, expr.span);
    emitBinaryExpr(static_cast<const wvmcc::parser::BinaryExpr&>(*assign));
    emit(WasmVM::Instr::Drop{});                // discard the new value
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tmp}); // push old value
    if (once) symbolTable_.popScope();
}

// True when `type` (qualifiers stripped) is the `_Bool` builtin.
static bool isBoolTypeNode(const wvmcc::parser::TypeNodePtr& type) {
    using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
    auto t = type;
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified) t = t->pointee;
    if (!t || t->kind != wvmcc::parser::TypeNode::Kind::Builtin) return false;
    for (auto s : t->simple) if (s == STS::Bool) return true;
    return false;
}

// #174: is `t` the type void (possibly qualified)?
static bool isVoidTypeNode(wvmcc::parser::TypeNodePtr t) {
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified) t = t->pointee;
    return t && t->kind == wvmcc::parser::TypeNode::Kind::Builtin
        && !t->simple.empty()
        && t->simple[0] == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
}

void FunctionCodegen::emitCastExpr(const wvmcc::parser::CastExpr& expr) {
    // #295: the bounds of a variably modified type name are evaluated where
    // the cast is reached (6.8p3), before its operand.
    if (isVmType(expr.type)) {
        emitVlaBounds(expr.type);
        emitVlaSizeChecks(expr.type, /*pushTop=*/false);
    }
    // #174: a cast to void evaluates its operand for its side effects and
    // discards the value (6.5.4p2, 6.3.2.2), so it pushes nothing.
    if (isVoidTypeNode(expr.type)) {
        emitExpr(expr.expr, false);
        if (exprLeavesValue(expr.expr)) emit(WasmVM::Instr::Drop{});
        return;
    }

    emitExpr(expr.expr, false);

    auto targetType = typeMap_.toWasmType(expr.type);
    auto sourceType = getExprType(expr.expr);

    // Cast to _Bool (6.3.1.2): the result is 0 if the operand compares equal to
    // 0, and 1 otherwise — a normalization, not a truncation. Test on the source
    // representation (before any lossy wrap) so high bits of a wide operand
    // still count.
    if (isBoolTypeNode(expr.type)) {
        emitToBool(this, sourceType);
        return;
    }

    // Source signedness drives integer widening / int->float conversion: an
    // unsigned source zero-extends (6.3.1.3) and uses the unsigned float
    // conversion (6.3.1.4), rather than sign-extending garbage high bits.
    bool srcUnsigned = typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.expr));
    if (sourceType == targetType) {
        // no-op (width narrowing below still applies for char/short targets)
    } else {
        emitConvert(this, sourceType, targetType, srcUnsigned,
                    isUnsignedConversionTarget(typeMap_, expr.type));
    }

    // Conversion to a narrow integer type (6.3.1.3): char/short are represented
    // as i32, so the value must additionally be reduced to the target width.
    emitIntegerNarrow(expr.type);
}

void FunctionCodegen::emitAssignmentConversion(const wvmcc::parser::TypeNodePtr& targetType,
                                              WasmVM::ValueType rhsVt,
                                              WasmVM::ValueType targetVt,
                                              bool rhsUnsigned) {
    // #233: to _Bool, any value that compares unequal to 0 becomes 1
    // (6.3.1.2), tested before any truncation. The store width alone would
    // not do it — `i32.store8` of 42 keeps 42.
    emitScalarConversion(this, typeMap_, rhsVt, targetType, targetVt, rhsUnsigned);
    // A char/short lvalue truncates to its width. Memory gets that from the
    // narrow store instruction, but the value *of the assignment expression*
    // is the staged raw i32, which carries no width of its own.
    emitIntegerNarrow(targetType);
}

void FunctionCodegen::emitIntegerNarrow(const wvmcc::parser::TypeNodePtr& targetType) {
    if (!targetType) return;
    if (typeMap_.toWasmType(targetType) != WasmVM::ValueType::i32) return; // only i32-width ints
    if (isBoolTypeNode(targetType)) return; // _Bool normalizes to 0/1 elsewhere
    size_t width = typeMap_.byteSize(targetType);
    bool isUnsigned = typeMap_.isUnsignedScalarInteger(targetType);
    if (width == 1) {
        if (isUnsigned) { emit(WasmVM::Instr::I32_const{0xFF}); emit(WasmVM::Instr::I32_and{}); }
        else { emit(WasmVM::Instr::I32_const{24}); emit(WasmVM::Instr::I32_shl{}); emit(WasmVM::Instr::I32_const{24}); emit(WasmVM::Instr::I32_shr_s{}); }
    } else if (width == 2) {
        if (isUnsigned) { emit(WasmVM::Instr::I32_const{0xFFFF}); emit(WasmVM::Instr::I32_and{}); }
        else { emit(WasmVM::Instr::I32_const{16}); emit(WasmVM::Instr::I32_shl{}); emit(WasmVM::Instr::I32_const{16}); emit(WasmVM::Instr::I32_shr_s{}); }
    }
}

void FunctionCodegen::emitStringLiteral(const wvmcc::parser::StringLiteral& expr) {
    if (!dataAllocator_) {
        emitUnimplemented("internal error: string literal requires a data allocator", expr.span);   // #324
        return;
    }
    // #168: a wide literal's terminator is one element of zeros; the allocator
    // appends one zero byte, so add the rest.
    size_t addr = dataAllocator_->internString(
        expr.value + std::string((size_t)expr.elemSize - 1, '\0'));
    // Record the data-pointer site BEFORE the emit() so we capture the
    // instruction index of the i64.const itself (not the next instruction).
    dataPtrSites_.push_back({instrBuffer_.size(), addr});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)addr});
}

void FunctionCodegen::emitVaBuiltin(const std::string& name,
                                    const wvmcc::parser::CallExpr& expr) {
    // Helper: assign the i64 value currently on top of the Wasm stack into
    // a ScalarLocal va_list variable identified by `apExpr`. Falls back to
    // a diagnostic if `apExpr` is not a plain identifier referring to a
    // ScalarLocal — wvmcc's va_list ABI assumes that form.
    auto assignTopToApLocal = [&](const wvmcc::parser::ExprPtr& apExpr) {
        if (apExpr && apExpr->kind == wvmcc::parser::Expr::Kind::Ident) {
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*apExpr);
            auto sym = symbolTable_.lookup(id.name);
            if (sym) {
                if (auto* sl = std::get_if<ScalarLocal>(&*sym)) {
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)sl->localIndex});
                    return;
                }
            }
        }
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: va_list argument must be a plain local variable";   // #317: Semantic::checkVaListLocal
        if (apExpr) d.span = apExpr->span;
        diagnostics_.push_back(std::move(d));
        emit(WasmVM::Instr::Drop{});
    };

    if (name == "__builtin_va_start") {
        // ap = __va_args_ptr (the hidden trailing param of the enclosing callee)
        if (expr.args.empty()) return;
        if (vaArgsPtrLocal_ < 0) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "internal error: __builtin_va_start used outside a variadic function";   // #317: Semantic::checkCall
            d.span = expr.span;
            diagnostics_.push_back(std::move(d));
            return;
        }
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)vaArgsPtrLocal_});
        assignTopToApLocal(expr.args[0]);
        return;
    }

    if (name == "__builtin_va_end") {
        return; // no-op
    }

    if (name == "__builtin_va_copy") {
        if (expr.args.size() < 2) return;
        emitExpr(expr.args[1]);
        assignTopToApLocal(expr.args[0]);
        return;
    }

    if (name == "__builtin_va_arg") {
        // Result type T comes from expr.vaArgType (parsed as a type-name).
        if (expr.args.empty()) return;
        auto vargType = expr.vaArgType;
        auto resultWasmType = vargType ? typeMap_.toWasmType(vargType)
                                       : WasmVM::ValueType::i32;

        // 1. Load *ap as i64 from mem[1]; coerce to T.
        emitExpr(expr.args[0]); // pointer value (i64) at ap
        emit(WasmVM::Instr::I64_load{1, 0, 3});
        if (resultWasmType == WasmVM::ValueType::i32) {
            emit(WasmVM::Instr::I32_wrap_i64{});
        } else if (resultWasmType == WasmVM::ValueType::f32) {
            // Slot holds a double (default promotion); reinterpret + demote.
            emit(WasmVM::Instr::F64_reinterpret_i64{});
            emit(WasmVM::Instr::F32_demote_f64{});
        } else if (resultWasmType == WasmVM::ValueType::f64) {
            emit(WasmVM::Instr::F64_reinterpret_i64{});
        }

        // 2. Stash the result in a temp, advance ap by 8, then push result back.
        int tmpLocal = allocRawLocal(resultWasmType);
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)tmpLocal});

        emitExpr(expr.args[0]); // current ap value
        emit(WasmVM::Instr::I64_const{8});
        emit(WasmVM::Instr::I64_add{});
        assignTopToApLocal(expr.args[0]);

        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tmpLocal});
        return;
    }
}

// A `long` type node — i64, and the element type of a jmp_buf.
wvmcc::parser::TypeNodePtr FunctionCodegen::makeLongTypeNode() const {
    auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
    tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
    tn->simple.push_back(
        wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Long);
    return tn;
}

// #133: the catch handler, emitted at the foot of the goto-dispatch loop.
//
// On entry the stack holds what `catch_ref` pushed: the jmp_buf address the
// longjmp named, the value it carried, and the exception itself. The buffer
// says which frame armed it; if it was not this one the exception belongs to a
// frame further out, so it is thrown onward untouched. That is what makes a
// longjmp cross intervening frames that also use setjmp.
//
// When it is ours, the callee frames the jump abandoned are dropped by putting
// the stack pointer back where this frame left it, the value and the resume
// flag are set for the setjmp call about to be re-evaluated, and the pending
// goto target is set to the site's label so re-entering the dispatch lands on
// the right statement.
void FunctionCodegen::emitLongjmpHandler(int dispatchLoopDepth) {
    constexpr WasmVM::index_t kStackPtrIdx = 0;
    auto longType = makeLongTypeNode();

    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)setjmpExnLocal_});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)setjmpRetLocal_});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)setjmpBufLocal_});

    // env[0] == this frame's pointer?
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpBufLocal_});
    emitTaggedLoad(longType);
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
    emit(WasmVM::Instr::I64_eq{});
    emit(WasmVM::Instr::If{std::nullopt});
    {
        // #300: SP back to this frame's end, fp + frameSize, which the
        // prologue left in frameEndLocal_ (the frame size is final only then).
        if (frameEndLocal_ < 0) frameEndLocal_ = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)frameEndLocal_});
        emit(WasmVM::Instr::Global_set{kStackPtrIdx});

        emit(WasmVM::Instr::I32_const{1});
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)setjmpResumedLocal_});

        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpBufLocal_});
        emit(WasmVM::Instr::I64_const{8});
        emit(WasmVM::Instr::I64_add{});
        emitTaggedLoad(longType);
        emit(WasmVM::Instr::I32_wrap_i64{});
        emit(WasmVM::Instr::Local_set{
            (WasmVM::index_t)ensureGotoTargetLocal()});

        emit(WasmVM::Instr::Br{
            (WasmVM::index_t)(currentBlockDepth_ - dispatchLoopDepth)});
    }
    emit(WasmVM::Instr::Else{});
    {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpExnLocal_});
        emit(WasmVM::Instr::Throw_ref{});
    }
    emit(WasmVM::Instr::End{});
}

// #133: reserve what the setjmp machinery in this function needs.
void FunctionCodegen::prepareSetjmp() {
    setjmpRetLocal_     = allocRawLocal(WasmVM::ValueType::i32);
    setjmpResumedLocal_ = allocRawLocal(WasmVM::ValueType::i32);
    setjmpBufLocal_     = allocRawLocal(WasmVM::ValueType::i64);
    setjmpExnLocal_     = allocRawLocal(WasmVM::ValueType::exnref);

    // A caught jmp_buf is recognised as this frame's by the frame pointer it
    // holds, so this frame must have one, and it must differ from every other
    // live frame's. Both follow from a non-empty frame: the shadow stack gives
    // each nested activation a higher pointer (it grows upward, #300). A function whose jmp_buf is a
    // global takes no addresses and would otherwise get no frame at all, so
    // reserve a word here to be sure it does.
    if (framePointerLocal_ == -1) {
        framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
    }
    if (frameSize_ == 0) frameSize_ = 8;

    // #298: a VLA live at a setjmp call must survive the longjmp back to it,
    // so each site keeps SP as it was at its call, and the resume puts it back
    // (the handler only resets SP to the frame's end). Without a VLA, SP at
    // every site is the frame's end already, so only a function that
    // declares a VLA gets these locals.
    if (declaresVla_) {
        for (size_t i = 0; i < setjmpSites_.labels.size(); ++i)
            setjmpSpLocals_.push_back(allocRawLocal(WasmVM::ValueType::i64));
    }
}

// #199: push 1 when a longjmp is resuming at the statement about to run, else
// 0. The resume flag alone is not enough: it is shared by every site in the
// function, and a resume aimed at a site nested inside this statement also
// has it set. Such a resume still has its goto target pending; the target is
// 0 only once this statement's own site label has consumed it.
void FunctionCodegen::emitResumingHere() {
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpResumedLocal_});
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)ensureGotoTargetLocal()});
    emit(WasmVM::Instr::I32_eqz{});
    emit(WasmVM::Instr::I32_and{});
}

// #133: __builtin_setjmp(env) — the saving half.
//
// Two things happen at this one call site, told apart at run time by the resume
// flag, because a resume re-enters the statement and so evaluates this call
// again:
//
//   original call — write this frame and this site into `env`, yield 0;
//   resume        — clear the flag and yield the value longjmp was given.
//
// Arming on the original call only is what makes `while (setjmp(e))` behave:
// the buffer keeps naming this site, and the value alternates.
void FunctionCodegen::emitSetjmpBuiltin(const wvmcc::parser::CallExpr& expr) {
    auto fail = [&](const char* msg) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = msg;
        d.span = expr.span;
        diagnostics_.push_back(std::move(d));
        emit(WasmVM::Instr::I32_const{0}); // keep the operand stack well-typed
    };
    if (expr.args.size() != 1) { fail("internal error: setjmp expects one argument"); return; }   // #317: Semantic::checkCall
    if (!moduleCg_) { fail("internal error: setjmp is not available here"); return; }   // #324
    if (moduleCg_->getCompileMode() != CompileMode::Linkable) {
        // The tag lives in libc's setjmp.c, and -ffreestanding links no libc,
        // so there would be nothing to resolve the import against. Say that
        // rather than emit a module that cannot be instantiated.
        fail("internal error: setjmp needs the hosted runtime; it is not available with "
             "-ffreestanding");   // #317: Semantic::checkCall
        return;
    }

    // Which site this is. The pre-pass recorded the call node, so a call it
    // could not label is recognised here rather than borrowing another's id.
    auto found = setjmpSites_.siteOfCall.find(&expr);
    if (found == setjmpSites_.siteOfCall.end()) {
        // #317: Semantic::checkCall reports this from the same site analysis.
        fail("internal error: setjmp cannot be used here: C17 7.13.1.1p4 allows it only as the "
             "entire controlling expression of an if, switch, while, do or for "
             "statement, as one operand of ==, !=, <, >, <= or >= with an integer "
             "constant expression, or as the operand of !, the result being that "
             "entire controlling expression, or as the entire expression of an "
             "expression statement (possibly cast to void); anywhere else, such "
             "as `int r = setjmp(env);` or `r = setjmp(env);`, the behavior is "
             "undefined (p5). Write, for example, `if (setjmp(env) == 0)` or "
             "`switch (setjmp(env))`");
        return;
    }
    const int labelId = idOf(setjmpSites_.labels[found->second]);
    // #298: this site's saved SP, when the function declares a VLA.
    const int spLocal = setjmpSpLocals_.empty() ? -1 : setjmpSpLocals_[found->second];

    // Make sure the tag exists, so the module imports it even if the catch is
    // emitted later.
    moduleCg_->longjmpTagForCatch();

    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpResumedLocal_});
    emit(WasmVM::Instr::If{std::nullopt});
    {
        // Resumed: consume the flag; the value is already in place.
        emit(WasmVM::Instr::I32_const{0});
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)setjmpResumedLocal_});
        // #298: SP back to its value at the call, above the VLAs live there.
        if (spLocal >= 0) {
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)spLocal});
            emit(WasmVM::Instr::Global_set{0});
        }
    }
    emit(WasmVM::Instr::Else{});
    {
        // Original call: env[0] = frame pointer, env[1] = label id, result 0.
        // The buffer is written through the tagged-pointer path, because a
        // jmp_buf can be a local (shadow stack, mem[1]) or a file-scope object
        // (mem[0]) and only the pointer's own tag says which.
        auto longType = makeLongTypeNode();
        emitExpr(expr.args[0]);
        emitConvert(this, getExprType(expr.args[0]), WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)setjmpBufLocal_});
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
        emitTaggedStore(longType);                        // env[0] = fp

        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpBufLocal_});
        emit(WasmVM::Instr::I64_const{8});
        emit(WasmVM::Instr::I64_add{});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)labelId});
        emitTaggedStore(longType);                        // env[1] = label id

        // #298: SP at this call. Saved on the original call only: while the
        // buffer is usable, every VLA in scope here is still allocated
        // (7.13.2.1p2), so re-arming the site would store the same value.
        if (spLocal >= 0) {
            emit(WasmVM::Instr::Global_get{0});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)spLocal});
        }

        emit(WasmVM::Instr::I32_const{0});
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)setjmpRetLocal_});
    }
    emit(WasmVM::Instr::End{});
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)setjmpRetLocal_});
}

// #133: __builtin_wvmcc_longjmp(env, val) — the throwing half of longjmp.
//
// Only libc's setjmp.c uses it, and using it is what makes a TU the owner of
// the longjmp tag: it defines and exports `__wvmcc_longjmp` rather than
// importing it. The payload is (jmp_buf address, value); the value is already
// normalized to non-zero by the caller, since 7.13.2.1p4 makes longjmp(env, 0)
// arrive at setjmp as 1.
//
// `throw` is stack-polymorphic, so nothing needs to follow it — which is what
// lets longjmp be _Noreturn.
void FunctionCodegen::emitLongjmpThrow(const wvmcc::parser::CallExpr& expr) {
    if (expr.args.size() != 2) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: __builtin_wvmcc_longjmp expects (jmp_buf, int)";
        d.span = expr.span;
        diagnostics_.push_back(std::move(d));
        return;
    }
    if (!moduleCg_) return;
    if (moduleCg_->hasLongjmpTag() && !moduleCg_->longjmpTagIsDefined()) {
        // This TU already imported the tag to catch with, and is now asked to
        // own it. Only libc's setjmp.c throws, and it calls no setjmp, so this
        // is a wvmcc-internal misuse rather than anything a user can write.
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: a translation unit cannot both define the longjmp tag and "
                    "call setjmp";
        d.span = expr.span;
        diagnostics_.push_back(std::move(d));
        return;
    }

    WasmVM::index_t tag = moduleCg_->longjmpTagForThrow();

    emitExpr(expr.args[0]);                       // jmp_buf address (i64)
    emitConvert(this, getExprType(expr.args[0]), WasmVM::ValueType::i64);
    emitExpr(expr.args[1]);                       // value (i32)
    emitConvert(this, getExprType(expr.args[1]), WasmVM::ValueType::i32);
    emit(WasmVM::Instr::Throw{tag});
}

// #162: __builtin_wvmcc_memory_size(N) / __builtin_wvmcc_memory_grow(N, delta).
// See the declaration for the interface. Memory N is already declared by the
// time a body is emitted: ModuleCodegen's pre-pass found this call and called
// ensureMemory(N), so a linkable TU imports env.__memory_N like it does for a
// wvmcc_memidx(N) object.
void FunctionCodegen::emitMemoryBuiltin(const std::string& name,
                                        const wvmcc::parser::CallExpr& expr) {
    const bool isGrow = name == kMemoryGrowBuiltin;
    auto fail = [&](const std::string& msg) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = msg;
        d.span = expr.span;
        diagnostics_.push_back(std::move(d));
        emit(WasmVM::Instr::I64_const{-1}); // keep the operand stack well-typed
    };
    if (expr.args.size() != (isGrow ? 2u : 1u)) {
        // #317: Semantic::checkCall reports this and the three checks below.
        fail("internal error: " + name + (isGrow ? " expects (memory index, page count)"
                                              : " expects (memory index)"));
        return;
    }
    // #322: the index Semantic computed (it resolves enumeration constants).
    auto n = expr.memoryIndex;
    if (!n) {
        fail("internal error: the memory index of " + name
             + " must be an integer constant expression");
        return;
    }
    if (*n < 0 || *n > 14) {
        fail("internal error: " + name + ": memory index " + std::to_string(*n)
             + " is out of range (0..14)");
        return;
    }
    if (isGrow && *n == 1) {
        fail("internal error: " + name + ": mem[1] is the shadow stack, which cannot be grown");
        return;
    }
    const auto memidx = (WasmVM::index_t)*n;
    if (memidx > maxMemidx()) {
        // The pre-pass should have declared it; reaching here is a wvmcc bug.
        fail("internal error: " + name + ": memory " + std::to_string(*n)   // #324
             + " was not declared for this translation unit");
        return;
    }
    if (isGrow) {
        // The page count converts to `unsigned long` as by assignment.
        emitExpr(expr.args[1]);
        emitConvert(this, getExprType(expr.args[1]), WasmVM::ValueType::i64,
                    typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.args[1])),
                    /*toUnsigned=*/true);
        emit(WasmVM::Instr::Memory_grow{memidx});
    } else {
        emit(WasmVM::Instr::Memory_size{memidx});
    }
}

// The parameter types inside a function type keep typedef-names as written (a
// Builtin with only `text`), and toWasmType maps such a node to i32. So a
// call through `void (*visit)(int, sink)`, with `sink` a typedef for a
// pointer, passed the pointer as an i32 and asked call_indirect for a type
// the callee -- whose own parameters arrive resolved -- does not have:
// "function type unmatch" at run time; a typedef'd struct passed by value
// failed validation. The parameters are resolved here, past qualifiers.
wvmcc::parser::TypeNodePtr FunctionCodegen::indirectCalleeType(const wvmcc::parser::ExprPtr& callee) const {
    using Kind = wvmcc::parser::TypeNode::Kind;
    auto fn = getExprTypeNode(callee);
    if (fn && fn->kind == Kind::Pointer) fn = fn->pointee;
    if (!fn || fn->kind != Kind::Function) return nullptr;
    if (!semantic_) return fn;
    auto resolve = [&](const wvmcc::parser::TypeNodePtr& p) -> wvmcc::parser::TypeNodePtr {
        if (p && p->kind == Kind::Qualified && p->pointee) {
            auto inner = semantic_->resolveTypeNameTypedefs(p->pointee);
            if (inner == p->pointee) return p;
            auto copy = std::make_shared<wvmcc::parser::TypeNode>(*p);
            copy->pointee = inner;
            return copy;
        }
        return semantic_->resolveTypeNameTypedefs(p);
    };
    auto copy = std::make_shared<wvmcc::parser::TypeNode>(*fn);
    for (auto& p : copy->params) p = resolve(p);
    return copy;
}

void FunctionCodegen::emitCallExpr(const wvmcc::parser::CallExpr& expr) {
    constexpr WasmVM::index_t kStackPtrIdx = 0;

    // Direct call iff the callee is a bare identifier referring to a known
    // function symbol. Otherwise this is an indirect (function-pointer) call
    // and we lower it via `call_indirect`.
    bool isDirect = false;
    std::string directName;
    if (expr.callee && expr.callee->kind == wvmcc::parser::Expr::Kind::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*expr.callee);
        if (symbolTable_.lookupFunction(id.name).has_value()) {
            isDirect = true;
            directName = id.name;
        }
    }

    // __builtin_va_* are recognized by name and lowered inline. They are not
    // real Wasm functions; the symbol table never registers them.
    if (expr.callee && expr.callee->kind == wvmcc::parser::Expr::Kind::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*expr.callee);
        if (id.name == "__builtin_va_start" || id.name == "__builtin_va_end"
            || id.name == "__builtin_va_copy" || id.name == "__builtin_va_arg") {
            emitVaBuiltin(id.name, expr);
            return;
        }
        if (id.name == "__builtin_wvmcc_longjmp") {
            emitLongjmpThrow(expr);
            return;
        }
        if (isMemoryBuiltin(id.name)) {
            emitMemoryBuiltin(id.name, expr);
            return;
        }
        if (id.name == wvmcc::parser::setjmpsites::kSetjmpBuiltin) {
            emitSetjmpBuiltin(expr);
            return;
        }
    }

    // Determine variadic-ness and named-parameter count of the callee.
    bool calleeIsVariadic = false;
    int namedParamCount = 0;
    if (isDirect) {
        auto funcSym = symbolTable_.lookupFunction(directName);
        if (funcSym) {
            calleeIsVariadic = funcSym->isVariadic;
            namedParamCount = funcSym->namedParamCount;
        }
    } else {
        auto calleeType = getExprTypeNode(expr.callee);
        auto fnNode = calleeType;
        if (fnNode && fnNode->kind == wvmcc::parser::TypeNode::Kind::Pointer) {
            fnNode = fnNode->pointee;
        }
        if (fnNode && fnNode->kind == wvmcc::parser::TypeNode::Kind::Function) {
            calleeIsVariadic = fnNode->isVariadic;
            namedParamCount = static_cast<int>(fnNode->params.size());
        }
    }

    // Check if callee returns a struct (needs hidden sret buffer).
    wvmcc::parser::TypeNodePtr calleeRetType;
    int sretBufLocal = -1;

    // A direct call to a `_Noreturn` function (exit, abort, …) never returns,
    // so the path after it is unreachable. Emitting a trailing `unreachable`
    // keeps a non-void caller valid when such a call is its last statement —
    // otherwise control falls through to the function `end` with nothing on the
    // operand stack, which the Wasm validator rejects. Indirect calls can't be
    // proven no-return, so they're left as ordinary calls.
    bool calleeNoReturn = false;

    if (isDirect) {
        auto funcSym = symbolTable_.lookupFunction(directName);
        if (funcSym && funcSym->type
            && (funcSym->type->kind == wvmcc::parser::TypeNode::Kind::Struct
                || funcSym->type->kind == wvmcc::parser::TypeNode::Kind::Union)) {
            calleeRetType = funcSym->type;
        }
        if (funcSym) calleeNoReturn = funcSym->noReturn;
    } else {
        // A call through a pointer to a struct-returning function uses the
        // same sret ABI the callee was compiled with: a leading i64 buffer
        // parameter and no result. The return type comes from the pointee's
        // function type. Without this the call got no buffer and asked for
        // the struct as an i64 *result*, which never matched the callee's
        // type and failed the call_indirect check (#147).
        auto fnType = getExprTypeNode(expr.callee);
        if (fnType && fnType->kind == wvmcc::parser::TypeNode::Kind::Pointer) fnType = fnType->pointee;
        if (fnType && fnType->kind == wvmcc::parser::TypeNode::Kind::Function && fnType->element) {
            const auto& ret = fnType->element;
            if (ret->kind == wvmcc::parser::TypeNode::Kind::Struct
                || ret->kind == wvmcc::parser::TypeNode::Kind::Union) {
                calleeRetType = ret;
            }
        }
    }

    if (calleeRetType) {
        // Allocate a shadow-stack buffer for the returned struct.
        if (framePointerLocal_ == -1) {
            framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
        }
        size_t align = typeMap_.byteAlignment(calleeRetType);
        size_t size  = typeMap_.byteSize(calleeRetType);
        noteFrameAlignment(align);   // #169
        if (align > 1) frameSize_ = (frameSize_ + align - 1) & ~(align - 1);
        size_t bufOff = frameSize_;
        frameSize_ += size;
        frameObjects_.push_back({bufOff, size});   // #13

        // Emit buffer address as hidden sret first argument.
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)bufOff});
        emit(WasmVM::Instr::I64_add{});
        sretBufLocal = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)sretBufLocal});
    }

    auto emitDirectCall = [&]() {
        auto funcSym = symbolTable_.lookupFunction(directName);
        // funcIndex -1: an internal-linkage declaration with no definition in
        // this TU and deliberately no import (see registerFunctionDeclaration).
        // Semantic rejects this as a 6.9p3 violation before codegen runs, so
        // reaching here means that check was bypassed — say so rather than
        // emitting `call -1`.
        if (funcSym->funcIndex < 0) {
            emitUnimplemented("internal error: call to static function '" + directName   // #324: Semantic 6.9p3
                              + "' with no definition in this translation unit",
                              expr.span);
            return;
        }
        emit(WasmVM::Instr::Call{(WasmVM::index_t)funcSym->funcIndex});
    };

    auto emitIndirectCall = [&]() {
        // #79: function pointers are tagged-i64 funcref-table slots. Push the
        // pointer value (the table index, after masking the tag) and use
        // call_indirect <table 0> <typeidx>.
        size_t diagsBeforeCallee = diagnostics_.size();
        emitExpr(expr.callee, false);

        std::optional<WasmVM::index_t> typeIdx;
        auto fnNode = indirectCalleeType(expr.callee);
        if (fnNode && moduleCg_) {
            WasmVM::FuncType ft;
            if (calleeRetType) {
                // sret ABI (#147): the buffer address is the first parameter
                // and there is no Wasm result; the address was pushed ahead
                // of the arguments above, exactly as for a direct call.
                ft.params.push_back(WasmVM::ValueType::i64);
            } else if (fnNode->element) {
                bool isVoid = fnNode->element->kind == wvmcc::parser::TypeNode::Kind::Builtin
                              && !fnNode->element->simple.empty()
                              && fnNode->element->simple[0]
                                 == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
                if (!isVoid) ft.results.push_back(typeMap_.toWasmType(fnNode->element));
            }
            // A lone `(void)` parameter list means zero parameters — don't
            // synthesize a spurious i32 param (which would mismatch the callee's
            // real type and underflow the operand stack on a no-arg call).
            auto isVoidParam = [](const wvmcc::parser::TypeNodePtr& p) {
                return p && p->kind == wvmcc::parser::TypeNode::Kind::Builtin
                    && p->simple.size() == 1
                    && p->simple[0]
                       == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
            };
            if (!(fnNode->params.size() == 1 && isVoidParam(fnNode->params[0]))) {
                for (const auto& p : fnNode->params) {
                    ft.params.push_back(typeMap_.toWasmType(p));
                }
            }
            if (fnNode->isVariadic) {
                ft.params.push_back(WasmVM::ValueType::i64); // trailing va_args ptr
            }
            typeIdx = moduleCg_->internFuncType(ft);
        }
        if (!typeIdx && expr.callee && expr.callee->kind == wvmcc::parser::Expr::Kind::Ident && moduleCg_) {
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*expr.callee);
            typeIdx = moduleCg_->getFuncTypeIdx(id.name);
        }

        if (!typeIdx) {
            emit(WasmVM::Instr::Unreachable{});
            // #27: if emitting the callee already diagnosed the root cause
            // (e.g. an undeclared identifier), don't stack a second error on
            // the same call expression.
            if (diagnostics_.size() == diagsBeforeCallee) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "internal error: indirect call: unable to determine callee type";   // #324: Semantic
                d.span = expr.span;
                diagnostics_.push_back(std::move(d));
            }
            return;
        }

        // Mask off the function-pointer tag to recover the table slot, narrow
        // to i32, and dispatch through funcref table 0.
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)kPtrOffMask});
        emit(WasmVM::Instr::I64_and{});
        emit(WasmVM::Instr::I32_wrap_i64{});
        emit(WasmVM::Instr::Call_indirect{(WasmVM::index_t)0, *typeIdx});
    };

    if (!calleeIsVariadic) {
        // Non-variadic path: push args in order, call.
        // Coerce each argument to the parameter's Wasm value type so
        // passing e.g. an `int` literal (i32) to a `size_t` (i64)
        // parameter doesn't break validation. A direct call reads them off
        // the function symbol; an indirect one off the pointee's function
        // type — it used to get none, so `f(3)` with `long (*f)(long)` pushed
        // an i32 against an i64 parameter (#146).
        std::vector<WasmVM::ValueType> paramTypes;
        std::vector<wvmcc::parser::TypeNodePtr> paramTypeNodes;
        if (isDirect) {
            auto funcSym = symbolTable_.lookupFunction(directName);
            if (funcSym) { paramTypes = funcSym->paramTypes; paramTypeNodes = funcSym->paramTypeNodes; }
        } else {
            auto fn = indirectCalleeType(expr.callee);
            if (fn) {
                for (const auto& p : fn->params) paramTypes.push_back(typeMap_.toWasmType(p));
                paramTypeNodes = fn->params;
            }
        }
        for (size_t i = 0; i < expr.args.size(); ++i) {
            if (isStructOrUnionExpr(expr.args[i])) {
                // Passed by value: the callee gets a copy, not the caller's
                // object (#135). No conversion applies to an aggregate.
                emitAggregateArgument(expr.args[i], getExprTypeNode(expr.args[i]));
                continue;
            }
            emitExpr(expr.args[i]);
            if (i < paramTypes.size()) {
                // Convert each argument to the parameter type as by assignment
                // (6.5.2.2p7), including int<->float, so e.g. `take_int(2.9)` or
                // `take_double(3)` neither mistypes the operand stack nor passes
                // an unconverted value.
                // #233: a _Bool parameter gets 0/1 from the value itself.
                if (i < paramTypeNodes.size())
                    emitScalarConversion(this, typeMap_, getExprType(expr.args[i]),
                                         paramTypeNodes[i], paramTypes[i],
                                         typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.args[i])));
                else
                    emitConvert(this, getExprType(expr.args[i]), paramTypes[i],
                                typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.args[i])));
                // #249: a char/short parameter gets the value reduced to its
                // width, as assignment does (6.5.2.2p7).
                if (i < paramTypeNodes.size())
                    emitIntegerNarrow(paramTypeNodes[i]);
            }
        }
        if (isDirect) {
            emitDirectCall();
        } else {
            emitIndirectCall();
        }
        if (calleeNoReturn) emit(WasmVM::Instr::Unreachable{});
        if (sretBufLocal != -1) {
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)sretBufLocal});
        }
        return;
    }

    // Variadic call: spill extra args onto the shadow stack as i64 slots,
    // pass the spill base as a hidden trailing i64 parameter, restore SP.
    int totalArgs = static_cast<int>(expr.args.size());
    if (totalArgs < namedParamCount) namedParamCount = totalArgs; // recover gracefully
    int numVariadic = totalArgs - namedParamCount;
    size_t spillSize = static_cast<size_t>(numVariadic) * 8;

    // 1. Push named args (left-to-right), each converted to its parameter's
    // Wasm value type as by assignment (6.5.2.2p7) — exactly as the
    // non-variadic path does. Without this, e.g. `snprintf(0, 0, ...)` pushes
    // i32 literals into the i64 `char*`/`size_t` named parameters and fails
    // validation (LIBC-stdio-snprintf).
    std::vector<WasmVM::ValueType> namedParamTypes;
    std::vector<wvmcc::parser::TypeNodePtr> namedParamTypeNodes;
    if (isDirect) {
        auto funcSym = symbolTable_.lookupFunction(directName);
        if (funcSym) { namedParamTypes = funcSym->paramTypes; namedParamTypeNodes = funcSym->paramTypeNodes; }
    } else {
        auto fnNode = indirectCalleeType(expr.callee);
        if (fnNode) {
            for (const auto& p : fnNode->params)
                namedParamTypes.push_back(typeMap_.toWasmType(p));
            namedParamTypeNodes = fnNode->params;
        }
    }
    for (int i = 0; i < namedParamCount; ++i) {
        if (isStructOrUnionExpr(expr.args[i])) {
            emitAggregateArgument(expr.args[i], getExprTypeNode(expr.args[i]));
            continue;
        }
        emitExpr(expr.args[i]);
        if (i < (int)namedParamTypes.size()) {
            // #233: a _Bool parameter gets 0/1 from the value itself.
            if (i < (int)namedParamTypeNodes.size())
                emitScalarConversion(this, typeMap_, getExprType(expr.args[i]),
                                     namedParamTypeNodes[i], namedParamTypes[i],
                                     typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.args[i])));
            else
                emitConvert(this, getExprType(expr.args[i]), namedParamTypes[i],
                            typeMap_.isUnsignedScalarInteger(getExprTypeNode(expr.args[i])));
        }
        // #249: a char/short parameter gets the value reduced to its width.
        if (i < (int)namedParamTypeNodes.size())
            emitIntegerNarrow(namedParamTypeNodes[i]);
    }

    // 2. Save current SP into a local.
    int savedSpLocal = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Global_get{kStackPtrIdx});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)savedSpLocal});

    int spillBaseLocal = savedSpLocal; // the spill base is the current SP
    if (numVariadic > 0) {
        // 3. (#300) The spill area is [SP, SP + spillSize): reserve its end,
        //    then SP = end.
        int spillEndLocal = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)savedSpLocal});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)spillSize});
        emit(WasmVM::Instr::I64_add{});
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)spillEndLocal});
        emitStackReserve(spillEndLocal);
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)spillEndLocal});
        emit(WasmVM::Instr::Global_set{kStackPtrIdx});

        // 4. Store each variadic arg as i64 at [spillBase + 8*i] in mem[1].
        for (int i = 0; i < numVariadic; ++i) {
            const auto& varg = expr.args[namedParamCount + i];
            auto vargType = getExprTypeNode(varg);
            auto vargWasmType = vargType ? typeMap_.toWasmType(vargType)
                                         : WasmVM::ValueType::i32;

            if (vargType
                && (vargType->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || vargType->kind == wvmcc::parser::TypeNode::Kind::Union)) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "internal error: variadic struct-by-value arguments not yet supported";   // #317: Semantic::checkCall
                d.span = varg->span;
                diagnostics_.push_back(std::move(d));
            }

            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)spillBaseLocal});
            emitExpr(varg);

            // Default argument promotions: char/short→int (already i32),
            // float→double. Then store as i64.
            if (vargWasmType == WasmVM::ValueType::f32) {
                emit(WasmVM::Instr::F64_promote_f32{});
                emit(WasmVM::Instr::I64_reinterpret_f64{});
            } else if (vargWasmType == WasmVM::ValueType::f64) {
                emit(WasmVM::Instr::I64_reinterpret_f64{});
            } else if (vargWasmType == WasmVM::ValueType::i32) {
                emit(WasmVM::Instr::I64_extend_i32_s{});
            }

            emit(WasmVM::Instr::I64_store{
                /*memidx=*/1,
                /*offset=*/static_cast<WasmVM::offset_t>(8 * i),
                /*align=*/3});
        }
    }

    // 5. Push spill base as hidden trailing i64 arg (or savedSp if no variadic args).
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)spillBaseLocal});

    // 6. Emit the call.
    if (isDirect) {
        emitDirectCall();
    } else {
        emitIndirectCall();
    }

    // A no-return variadic callee never comes back; mark the rest unreachable
    // (the SP restore below becomes dead but stays valid under the polymorphic
    // post-`unreachable` stack).
    if (calleeNoReturn) emit(WasmVM::Instr::Unreachable{});

    // 7. Restore SP from saved value if we changed it.
    if (numVariadic > 0) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)savedSpLocal});
        emit(WasmVM::Instr::Global_set{kStackPtrIdx});
    }

    if (sretBufLocal != -1) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)sretBufLocal});
    }
}

const FunctionCodegen::AddrKind FunctionCodegen::AddrKind::Mem0 = FunctionCodegen::AddrKind::mem(0);
const FunctionCodegen::AddrKind FunctionCodegen::AddrKind::Mem1 = FunctionCodegen::AddrKind::mem(1);
const FunctionCodegen::AddrKind FunctionCodegen::AddrKind::Dynamic =
    FunctionCodegen::AddrKind{FunctionCodegen::AddrKind::KDynamic, 0};

uint8_t FunctionCodegen::maxMemidx() const {
    return moduleCg_ ? moduleCg_->maxDataMemidx() : 1;
}

// #153: a nibble above this TU's bound names a memory the TU never imported, so
// no arm of the tag dispatch can reach it. Falling through to the mem[0] arm
// stored at the same offset in mem[0], silently; trap instead. Such a pointer
// comes from another TU, and a TU that dereferences it needs a wvmcc_memidx(N)
// declaration to import mem[N].
void FunctionCodegen::emitTrapAboveMemidxBound(int nibbleLocal) {
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)nibbleLocal});
    emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)maxMemidx()});
    emit(WasmVM::Instr::I32_gt_u{});
    emit(WasmVM::Instr::If{std::nullopt});
    emit(WasmVM::Instr::Unreachable{});
    emit(WasmVM::Instr::End{});
}

FunctionCodegen::AddrKind FunctionCodegen::addressKind(const wvmcc::parser::Expr* e) {
    using K = wvmcc::parser::Expr::Kind;
    if (!e) return AddrKind::Mem1;
    switch (e->kind) {
        case K::Ident: {
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*e);
            auto sym = symbolTable_.lookup(id.name);
            // File-scope variables (GlobalMem) are static, in their declared
            // memory (mem[0] by default, or a wvmcc_memidx(N) placement);
            // address-taken / aggregate locals (MemoryLocal) are static mem[1].
            if (sym) {
                if (auto* gm = std::get_if<GlobalMem>(&*sym)) return AddrKind::mem(gm->memidx);
                // A Wasm local whose C type is an aggregate is a struct or union
                // *parameter*: it holds the caller's address, and which memory
                // that address is in is only known at run time. Reading its
                // members with a static mem[1] load was #135 — a struct defined
                // at file scope lives in mem[0] and came back as whatever mem[1]
                // happened to hold. (An aggregate *local* is a MemoryLocal, a
                // frame offset, and stays static mem[1].)
                if (auto* sl = std::get_if<ScalarLocal>(&*sym)) {
                    if (sl->type
                        && (sl->type->kind == wvmcc::parser::TypeNode::Kind::Struct
                            || sl->type->kind == wvmcc::parser::TypeNode::Kind::Union)) {
                        return AddrKind::Dynamic;
                    }
                }
            }
            return AddrKind::Mem1;
        }
        case K::Member: {
            const auto& m = static_cast<const wvmcc::parser::MemberExpr&>(*e);
            if (m.isArrow) {                             // through a pointer value
                const auto c = claimedMemspace(getExprTypeNode(m.base));
                return c ? AddrKind::claimed(*c) : AddrKind::Dynamic;
            }
            return addressKind(m.base.get());            // `.` follows the base
        }
        case K::Index: {
            const auto& ix = static_cast<const wvmcc::parser::IndexExpr&>(*e);
            // The pointer/array operand may be either side (`2[a]` == `a[2]`).
            auto bt = getExprTypeNode(ix.base);
            const wvmcc::parser::Expr* ptrSide = ix.base.get();
            auto pt = bt;
            auto isPtrArr = [](const wvmcc::parser::TypeNodePtr& t) {
                return t && (t->kind == wvmcc::parser::TypeNode::Kind::Pointer
                             || t->kind == wvmcc::parser::TypeNode::Kind::Array);
            };
            if (!isPtrArr(bt)) {
                auto it = getExprTypeNode(ix.index);
                if (isPtrArr(it)) { ptrSide = ix.index.get(); pt = it; }
            }
            if (pt && pt->kind == wvmcc::parser::TypeNode::Kind::Pointer) {
                const auto c = claimedMemspace(pt);   // indexing a pointer value
                return c ? AddrKind::claimed(*c) : AddrKind::Dynamic;
            }
            return addressKind(ptrSide);                 // array index follows base
        }
        case K::Unary: {
            const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*e);
            if (u.op == "*") {                           // deref of a pointer value
                const auto c = claimedMemspace(getExprTypeNode(u.rhs));
                return c ? AddrKind::claimed(*c) : AddrKind::Dynamic;
            }
            return addressKind(u.rhs.get());
        }
        case K::CompoundLiteral:
            // A compound literal inside a function body is an automatic object
            // living in the shadow-stack frame (mem[1]); emitCompoundLiteralExpr
            // leaves its untagged frame address, so member/index access does a
            // static mem[1] load. (File-scope literals go through the global
            // path, not here.)
            return AddrKind::Mem1;
        case K::Call:
            // A call whose value is an *object* address is one returning a
            // struct or union: that object lives in the sret buffer, which the
            // caller allocated in its own frame. So it is mem[1] outright, not
            // something to dispatch on — and the address is handed out untagged,
            // so dispatching read nibble 0 and went to mem[0], out of bounds
            // (#137). A call returning a *pointer* never reaches here: the
            // deref, arrow or index around it answers Dynamic first.
            return AddrKind::Mem1;
        case K::Binary: {
            // A comma expression is its right operand (6.5.17p2), address and
            // all. Every other binary operator computes a pointer value, which
            // is opaque.
            const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*e);
            if (b.op == ",") return addressKind(b.rhs.get());
            return AddrKind::Dynamic;
        }
        case K::Ternary:
            // An aggregate conditional yields the chosen operand's address
            // *tagged* (see emitExpr), precisely so that it can be treated as
            // opaque here: the two operands may be in different memories.
            return AddrKind::Dynamic;

        default:
            // Any computed pointer value (a cast, pointer arithmetic) is opaque
            // — dispatch on its tag at the access site.
            return AddrKind::Dynamic;
    }
}

// OR the memidx tag onto the i64 address on top of the stack. A static access
// to memory N (N>=1) stamps nibble N; mem[0] and Dynamic (already-tagged) are
// no-ops.
// #333 ------------------------------------------------------------------------

std::optional<uint8_t> FunctionCodegen::claimedMemspace(const wvmcc::parser::TypeNodePtr& ptrType) const {
    using TK = wvmcc::parser::TypeNode::Kind;
    auto t = ptrType;
    while (t && t->kind == TK::Qualified && t->pointee) t = t->pointee;
    if (!t || t->kind != TK::Pointer) return std::nullopt;
    auto pe = t->pointee;
    if (pe && semantic_) pe = semantic_->resolveTypeNameTypedefs(pe);
    while (pe && pe->kind == TK::Qualified && pe->pointee) pe = pe->pointee;
    if (pe && pe->kind == TK::Builtin) return pe->memspace;   // #336: a claimed scalar typedef
    if (!pe || (pe->kind != TK::Struct && pe->kind != TK::Union) || !pe->su) return std::nullopt;
    return pe->su->memspace;
}

void FunctionCodegen::emitClaimedAddress(uint8_t m) {
    if (moduleCg_ && moduleCg_->checkMemoryClaims()) {
        const int tagged = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)tagged});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)kMemidxShift});
        emit(WasmVM::Instr::I64_shr_u{});
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)m});
        emit(WasmVM::Instr::I64_ne{});
        emit(WasmVM::Instr::If{std::nullopt});
        emit(WasmVM::Instr::Unreachable{});
        emit(WasmVM::Instr::End{});
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)tagged});
    }
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)kPtrOffMask});
    emit(WasmVM::Instr::I64_and{});
}

void FunctionCodegen::emitAccessLoad(AddrKind k, const wvmcc::parser::TypeNodePtr& type) {
    if (k.kind == AddrKind::KDynamic) { emitTaggedLoad(type); return; }
    if (k.kind == AddrKind::KClaimed) emitClaimedAddress(k.memidx);
    emit(typeMap_.makeLoad(type, k.memidx));
}

void FunctionCodegen::emitAccessStore(AddrKind k, const wvmcc::parser::TypeNodePtr& type) {
    if (k.kind == AddrKind::KDynamic) { emitTaggedStore(type); return; }
    if (k.kind == AddrKind::KClaimed) {
        const int val = allocRawLocal(typeMap_.toWasmType(type));
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)val});
        emitClaimedAddress(k.memidx);
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)val});
    }
    emit(typeMap_.makeStore(type, k.memidx));
}

void FunctionCodegen::emitApplyTag(AddrKind k) {
    // A Dynamic or Claimed address is a pointer value that already carries its
    // tag (#333).
    if (k.kind != AddrKind::KStatic || k.memidx == 0) return;
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)((int64_t)k.memidx << kMemidxShift)});
    emit(WasmVM::Instr::I64_or{});
}

// #341: Dynamic addresses as (root, offset). ---------------------------------
//
// Pointer arithmetic never changes the tag (every object is below 2^60), so an
// access reads the tag from the pointer value it is rooted at, not from the
// derived address. Every access through `p` then tests the same value, which a
// generic pass can reuse (common subexpressions) or move out of a loop
// (loop-invariant code motion); codegen itself caches nothing.

void FunctionCodegen::addDynOffset(DynAddr& a, bool subtract) {
    // [x] -> (); a's offset becomes offset ± x. A fresh local each time: a
    // DynAddr may be a copy of a cached one (splitPointers_), whose local must
    // not change under it.
    const int t = allocRawLocal(WasmVM::ValueType::i64);
    if (subtract) {
        const int x = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)x});
        if (a.offLocal != -1) emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.offLocal});
        else emit(WasmVM::Instr::I64_const{0});
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)x});
        emit(WasmVM::Instr::I64_sub{});
    } else if (a.offLocal != -1) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.offLocal});
        emit(WasmVM::Instr::I64_add{});
    }
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)t});
    a.offLocal = t;
}

void FunctionCodegen::pushDynPointer(const DynAddr& a) {
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.root});
    if (a.offLocal != -1) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.offLocal});
        emit(WasmVM::Instr::I64_add{});
    }
    if (a.off != 0) {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)a.off});
        emit(WasmVM::Instr::I64_add{});
    }
}

void FunctionCodegen::pushDynMasked(const DynAddr& a) {
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.root});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)kPtrOffMask});
    emit(WasmVM::Instr::I64_and{});
    if (a.offLocal != -1) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.offLocal});
        emit(WasmVM::Instr::I64_add{});
    }
    if (a.off != 0) {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)a.off});
        emit(WasmVM::Instr::I64_add{});
    }
}

FunctionCodegen::DynAddr FunctionCodegen::emitPointerRoot(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    using TK = wvmcc::parser::TypeNode::Kind;
    if (e && e->kind == K::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*e);
        if (auto it = splitPointers_.find(id.name); it != splitPointers_.end()) return it->second;
        // A pointer held in a Wasm local is its own root: read the local at the
        // access rather than copying it, so that every access through it names
        // the same value.
        if (auto sym = symbolTable_.lookup(id.name)) {
            if (auto* sl = std::get_if<ScalarLocal>(&*sym); sl && !sl->isAddressTaken) {
                auto t = sl->type;
                while (t && t->kind == TK::Qualified && t->pointee) t = t->pointee;
                if (t && t->kind == TK::Pointer) {
                    DynAddr a;
                    a.root = sl->localIndex;
                    return a;
                }
            }
        }
    }
    if (e && e->kind == K::Binary) {
        // `p + i`, `i + p`, `p - i` (6.5.6): the root of p, moved by i elements.
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*e);
        auto lt = getExprTypeNode(b.lhs);
        auto rt = getExprTypeNode(b.rhs);
        auto ptrLike = [](const wvmcc::parser::TypeNodePtr& t) {
            return t && (t->kind == TK::Pointer || t->kind == TK::Array);
        };
        const bool lp = ptrLike(lt), rp = ptrLike(rt);
        if (lp != rp && (b.op == "+" || (b.op == "-" && lp))) {
            const auto& ptrExpr = lp ? b.lhs : b.rhs;
            const auto& intExpr = lp ? b.rhs : b.lhs;
            auto ptrType = lp ? lt : rt;
            auto pointee = ptrType->kind == TK::Pointer ? ptrType->pointee : ptrType->element;
            const bool vlaStride = isVlaType(pointee);
            size_t pointeeSize = 1;
            if (pointee && !vlaStride) { size_t sz = typeMap_.byteSize(pointee); if (sz) pointeeSize = sz; }
            DynAddr a = emitPointerRoot(ptrExpr);
            emitExpr(intExpr, false);
            if (getExprType(intExpr) == WasmVM::ValueType::i32)
                emit(WasmVM::Instr::I64_extend_i32_s{});
            if (vlaStride) {
                emitTypeSize(pointee);
                emit(WasmVM::Instr::I64_mul{});
            } else if (pointeeSize > 1) {
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)pointeeSize});
                emit(WasmVM::Instr::I64_mul{});
            }
            addDynOffset(a, b.op == "-");
            return a;
        }
    }
    emitExpr(e, false);
    DynAddr a;
    a.root = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)a.root});
    return a;
}

FunctionCodegen::DynAddr FunctionCodegen::emitDynamicAddress(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    if (e && (e->kind == K::Member || e->kind == K::Index
              || (e->kind == K::Unary
                  && static_cast<const wvmcc::parser::UnaryExpr&>(*e).op == "*")))
        return dynAddressOf(*e);
    // Anything else — a struct parameter, a conditional, a comma — leaves its
    // own (tagged) address, which is then its root.
    emitExpr(e, /*needLValue=*/true);
    DynAddr a;
    a.root = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)a.root});
    return a;
}

FunctionCodegen::DynAddr FunctionCodegen::dynAddressOf(const wvmcc::parser::Expr& expr) {
    using K = wvmcc::parser::Expr::Kind;
    using TK = wvmcc::parser::TypeNode::Kind;
    const auto* e = &expr;
    if (e->kind == K::Member) {
        const auto& m = static_cast<const wvmcc::parser::MemberExpr&>(*e);
        auto baseType = getExprTypeNode(m.base);
        if (m.isArrow && baseType && baseType->kind == TK::Pointer) baseType = baseType->pointee;
        DynAddr a = m.isArrow ? emitPointerRoot(m.base) : emitDynamicAddress(m.base);
        a.off += baseType ? (int64_t)typeMap_.getFieldOffset(baseType, m.member) : 0;
        return a;
    }
    if (e->kind == K::Index) {
        const auto& ix = static_cast<const wvmcc::parser::IndexExpr&>(*e);
        const wvmcc::parser::ExprPtr* baseE  = &ix.base;
        const wvmcc::parser::ExprPtr* indexE = &ix.index;
        auto baseType = getExprTypeNode(ix.base);
        auto isPtrArr = [](const wvmcc::parser::TypeNodePtr& t) {
            return t && (t->kind == TK::Pointer || t->kind == TK::Array);
        };
        if (!isPtrArr(baseType)) {
            auto idxType = getExprTypeNode(ix.index);
            if (isPtrArr(idxType)) { std::swap(baseE, indexE); baseType = idxType; }
        }
        wvmcc::parser::TypeNodePtr elemType;
        const bool baseIsPointer = baseType && baseType->kind == TK::Pointer;
        if (baseIsPointer) elemType = baseType->pointee;
        else if (baseType && baseType->kind == TK::Array) elemType = baseType->element;
        const bool vlaStride = isVlaType(elemType);
        const size_t elemSize = vlaStride ? 0 : elemType ? typeMap_.byteSize(elemType) : 4;
        DynAddr a = baseIsPointer ? emitPointerRoot(*baseE) : emitDynamicAddress(*baseE);
        emitExpr(*indexE, false);
        if (getExprType(*indexE) == WasmVM::ValueType::i32)
            emit(WasmVM::Instr::I64_extend_i32_s{});
        if (vlaStride) {
            emitTypeSize(elemType);
            emit(WasmVM::Instr::I64_mul{});
        } else if (elemSize > 1) {
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)elemSize});
            emit(WasmVM::Instr::I64_mul{});
        }
        addDynOffset(a);
        return a;
    }
    // `*p`
    return emitPointerRoot(static_cast<const wvmcc::parser::UnaryExpr&>(*e).rhs);
}

// Dispatch on root's tag: `arm(m)` runs under `tag == m` for m = 1..maxMemidx,
// and the last else is mem[0]. A tag above the bound names a memory this TU
// never imported (#153); it lands in that last else too and traps there, so
// it is only reached by an access that actually happens.
void FunctionCodegen::emitDynDispatch(const DynAddr& a, int maskedLocal,
                                      WasmVM::index_t* resultBlock,
                                      const std::function<void(uint8_t)>& arm) {
    const int nibble = allocRawLocal(WasmVM::ValueType::i32);
    // nibble as i32, to avoid the WasmVM i64-compare interpreter trap
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)a.root});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)kMemidxShift});
    emit(WasmVM::Instr::I64_shr_u{});
    emit(WasmVM::Instr::I32_wrap_i64{});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)nibble});
    pushDynMasked(a);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)maskedLocal});

    const uint8_t maxM = maxMemidx();
    for (uint8_t m = 1; m <= maxM; ++m) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)nibble});
        emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)m});
        emit(WasmVM::Instr::I32_eq{});
        if (resultBlock) emit(WasmVM::Instr::If{*resultBlock});
        else emit(WasmVM::Instr::If{std::nullopt});
        arm(m);
        emit(WasmVM::Instr::Else{});
    }
    emitTrapAboveMemidxBound(nibble);
    arm(0);
    for (uint8_t m = 1; m <= maxM; ++m) emit(WasmVM::Instr::End{});
}

void FunctionCodegen::emitDynLoad(const DynAddr& a, const wvmcc::parser::TypeNodePtr& type) {
    // Each arm yields the loaded value, so the chain of typed-result `if`s
    // leaves it on the stack. (It used to write into a result local instead,
    // for the #120 interpreter fault; WasmVM v1.5 fixed that and a probe on
    // both interpreters confirmed it before this was restored.)
    WasmVM::FuncType blockType;
    blockType.results.push_back(typeMap_.toWasmType(type));
    WasmVM::index_t resultBlock = moduleCg_->internFuncType(blockType);
    const int masked = allocRawLocal(WasmVM::ValueType::i64);
    emitDynDispatch(a, masked, &resultBlock, [&](uint8_t m) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)masked});
        emit(typeMap_.makeLoad(type, m));
    });
}

void FunctionCodegen::emitDynStore(const DynAddr& a, const wvmcc::parser::TypeNodePtr& type,
                                   int valLocal) {
    const int masked = allocRawLocal(WasmVM::ValueType::i64);
    emitDynDispatch(a, masked, nullptr, [&](uint8_t m) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)masked});
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)valLocal});
        emit(typeMap_.makeStore(type, m));
    });
}

FunctionCodegen::CopySide FunctionCodegen::emitCopySide(const wvmcc::parser::ExprPtr& e) {
    CopySide s{addressKind(e.get())};
    if (s.k.kind == AddrKind::KDynamic) {
        s.dyn = emitDynamicAddress(e);
        return s;
    }
    emitExpr(e, /*needLValue=*/true);
    s.local = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)s.local});
    return s;
}

void FunctionCodegen::pushCopySidePointer(const CopySide& s) {
    if (s.k.kind == AddrKind::KDynamic) { pushDynPointer(s.dyn); return; }
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)s.local});
    emitApplyTag(s.k);
}

// Copy an aggregate between two addresses, each either static (memory known at
// compile time, address raw) or Dynamic (a pointer value, memory known only at
// run time). emitBytewiseCopy needs a static index on each side, so a Dynamic
// side is dispatched on its root's tag and the copy emitted once per candidate
// memory (#139).
//
// This used to map a Dynamic side to mem[1] outright, on the theory that an
// opaque aggregate is a call result or a compound literal living in this
// frame. Both of those are static mem[1] now, so every Dynamic side is a real
// pointer — `*p`, `q->in`, a struct parameter — and it can name any memory.
// Copying `*p` for a mem[0] object read mem[1] instead, and a mem[1] pointer
// was used with its tag still set and trapped out of bounds.
//
// With both sides Dynamic the copy goes through a temporary in this frame, so
// it is two one-dimensional dispatches rather than one over every pair of
// memories.
void FunctionCodegen::emitAggregateCopy(CopySide dst, CopySide src, size_t size) {
    // #333: a Claimed side is a tagged pointer into a known memory; strip the
    // tag once and copy as from/to that static memory.
    auto unclaim = [&](CopySide& s) {
        if (s.k.kind != AddrKind::KClaimed) return;
        const int raw = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)s.local});
        emitClaimedAddress(s.k.memidx);
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)raw});
        s.local = raw;
        s.k = AddrKind::mem(s.k.memidx);
    };
    unclaim(dst);
    unclaim(src);
    const bool dstDyn = dst.k.kind == AddrKind::KDynamic;
    const bool srcDyn = src.k.kind == AddrKind::KDynamic;
    if (!dstDyn && !srcDyn) {
        emitBytewiseCopy(dst.local, dst.k.memidx, src.local, src.k.memidx, size);
        return;
    }
    if (srcDyn && !dstDyn) {
        const int masked = allocRawLocal(WasmVM::ValueType::i64);
        emitDynDispatch(src.dyn, masked, nullptr, [&](uint8_t m) {
            emitBytewiseCopy(dst.local, dst.k.memidx, masked, m, size);
        });
        return;
    }
    if (dstDyn && !srcDyn) {
        const int masked = allocRawLocal(WasmVM::ValueType::i64);
        emitDynDispatch(dst.dyn, masked, nullptr, [&](uint8_t m) {
            emitBytewiseCopy(masked, m, src.local, src.k.memidx, size);
        });
        return;
    }

    // Both Dynamic: stage through a fresh buffer in this frame.
    if (framePointerLocal_ == -1) {
        framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
    }
    constexpr size_t align = 8;
    frameSize_ = (frameSize_ + align - 1) & ~(align - 1);
    const size_t bufOff = frameSize_;
    frameSize_ += size;
    frameObjects_.push_back({bufOff, size});   // #13
    const int tmp = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)bufOff});
    emit(WasmVM::Instr::I64_add{});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)tmp});
    CopySide buf{AddrKind::Mem1};
    buf.local = tmp;
    emitAggregateCopy(buf, src, size);
    emitAggregateCopy(dst, buf, size);
}

bool FunctionCodegen::isStructOrUnionExpr(const wvmcc::parser::ExprPtr& e) {
    auto t = getExprTypeNode(e);
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified) t = t->pointee;
    return t && (t->kind == wvmcc::parser::TypeNode::Kind::Struct
                 || t->kind == wvmcc::parser::TypeNode::Kind::Union);
}

// #135: hand a callee its own copy of a struct or union argument.
//
// The ABI passes the address, so without a copy the callee would be reading and
// writing the caller's object — and 6.5.2.2p4 says an argument is a value, so a
// callee assigning to its parameter must not be visible here. The copy lives in
// this frame, which also means every struct argument's address is in mem[1],
// whatever memory the source was in.
void FunctionCodegen::emitAggregateArgument(const wvmcc::parser::ExprPtr& arg,
                                            const wvmcc::parser::TypeNodePtr& type) {
    // Source address, and which memory it names. A static one says so up front;
    // an opaque one — a dereferenced pointer, a forwarded parameter — carries
    // its memory in the pointer's tag and is only known at run time.
    const CopySide src = emitCopySide(arg);

    // Destination: a fresh buffer in this frame.
    if (framePointerLocal_ == -1) {
        framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
    }
    const size_t align = typeMap_.byteAlignment(type);
    const size_t size  = typeMap_.byteSize(type);
    noteFrameAlignment(align);   // #169
    if (align > 1) frameSize_ = (frameSize_ + align - 1) & ~(align - 1);
    const size_t bufOff = frameSize_;
    frameSize_ += size;
    frameObjects_.push_back({bufOff, size});   // #13

    const int dstAddr = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)bufOff});
    emit(WasmVM::Instr::I64_add{});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)dstAddr});

    // An opaque source carries its memory in the pointer's tag; a static one
    // says which up front. (A struct returned by value used to need naming here
    // as well, because its frame address was untagged while addressKind called
    // it opaque — that contradiction is gone.)
    CopySide dst{AddrKind::Mem1};
    dst.local = dstAddr;
    emitAggregateCopy(dst, src, size);

    // Pass the copy's address, tagged so the callee's member reads dispatch.
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)dstAddr});
    emitApplyTag(AddrKind::Mem1);
}

// [tagged-addr] -> dispatch on nibble, mask off tag, load `type`. The address
// is its own root (#341).
void FunctionCodegen::emitTaggedLoad(const wvmcc::parser::TypeNodePtr& type) {
    DynAddr a;
    a.root = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)a.root});
    emitDynLoad(a, type);
}

// [tagged-addr, value] -> dispatch on nibble, mask off tag, store `type`.
void FunctionCodegen::emitTaggedStore(const wvmcc::parser::TypeNodePtr& type) {
    const int valTmp = allocRawLocal(typeMap_.toWasmType(type));
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)valTmp});   // pop value
    DynAddr a;
    a.root = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)a.root});   // pop tagged addr
    emitDynStore(a, type, valTmp);
}

void FunctionCodegen::emitMemberAccessExpr(const wvmcc::parser::MemberExpr& expr, bool needLValue) {
    // Determine base struct type for field-offset lookup
    auto baseType = getExprTypeNode(expr.base);
    if (expr.isArrow && baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Pointer) {
        baseType = baseType->pointee;
    }

    size_t fieldOffset = baseType ? typeMap_.getFieldOffset(baseType, expr.member) : 0;
    auto fieldType     = baseType ? typeMap_.getFieldType(baseType, expr.member)   : nullptr;
    auto bitInfo       = baseType ? typeMap_.getFieldBitInfo(baseType, expr.member)
                                  : wvmcc::codegen::BitFieldInfo{};
    // `->` is rooted at a pointer value (Dynamic, tag-dispatched); `.` follows
    // the base's storage to a static memory.
    AddrKind k = addressKind(&expr);

    // #341: a Dynamic member read dispatches on the tag of the pointer it is
    // rooted at.
    if (!needLValue && k.kind == AddrKind::KDynamic && fieldType
        && fieldType->kind != wvmcc::parser::TypeNode::Kind::Array
        && fieldType->kind != wvmcc::parser::TypeNode::Kind::Struct
        && fieldType->kind != wvmcc::parser::TypeNode::Kind::Union) {
        emitDynLoad(dynAddressOf(expr), fieldType);
        if (bitInfo.isBitfield)
            emitBitfieldExtract(this, bitInfo,
                                typeMap_.toWasmType(fieldType) == WasmVM::ValueType::i64);
        return;
    }

    if (expr.isArrow) {
        emitExpr(expr.base, false);  // pointer value (tagged) is the base address
    } else {
        emitExpr(expr.base, true);   // lvalue address of the struct
    }

    if (fieldOffset > 0) {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)fieldOffset});
        emit(WasmVM::Instr::I64_add{});
    }

    if (!needLValue) {
        // A member of aggregate type does not load in value context: an array
        // member decays to a pointer to its first element (6.3.2.1p3), and a
        // nested struct/union yields its own address. Loading here would push
        // the member's first bytes where its address belongs -- `s.buf` would
        // evaluate to the first 8 bytes *of* the buffer instead of to it.
        // Same rule as an array element of aggregate type; see
        // emitArrayIndexExpr.
        const bool fieldIsAggregate = fieldType
            && (fieldType->kind == wvmcc::parser::TypeNode::Kind::Array
                || fieldType->kind == wvmcc::parser::TypeNode::Kind::Struct
                || fieldType->kind == wvmcc::parser::TypeNode::Kind::Union);
        if (fieldIsAggregate) {
            // Tag the address with the base's memidx so an opaque-pointer
            // deref dispatches to the right memory. A Dynamic base was reached
            // through a pointer value that already carries its own tag.
            if (k != AddrKind::Dynamic) emitApplyTag(k);
        } else {
            emitAccessLoad(k, fieldType);
            // Bit-field read: extract the field's bits from the loaded storage unit.
            if (bitInfo.isBitfield)
                emitBitfieldExtract(this, bitInfo,
                                    typeMap_.toWasmType(fieldType) == WasmVM::ValueType::i64);
        }
    }
}

void FunctionCodegen::emitArrayIndexExpr(const wvmcc::parser::IndexExpr& expr, bool needLValue) {
    // E1[E2] is *((E1)+(E2)) (6.5.2.1p2), and addition is commutative, so the
    // pointer/array operand may be either side — `2[a]` means `a[2]`. Pick the
    // pointer/array operand as the base and the other as the index.
    const wvmcc::parser::ExprPtr* baseE  = &expr.base;
    const wvmcc::parser::ExprPtr* indexE = &expr.index;
    auto baseType = getExprTypeNode(expr.base);
    auto isPtrArr = [](const wvmcc::parser::TypeNodePtr& t) {
        return t && (t->kind == wvmcc::parser::TypeNode::Kind::Pointer
                     || t->kind == wvmcc::parser::TypeNode::Kind::Array);
    };
    if (!isPtrArr(baseType)) {
        auto idxType = getExprTypeNode(expr.index);
        if (isPtrArr(idxType)) { std::swap(baseE, indexE); baseType = idxType; }
    }

    wvmcc::parser::TypeNodePtr elemType;
    bool baseIsPointer = false;
    if (baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Pointer) {
        elemType = baseType->pointee;
        baseIsPointer = true;
    } else if (baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Array) {
        elemType = baseType->element;
    }

    // #295: an element that is a VLA is reached by its run-time size.
    const bool vlaStride = isVlaType(elemType);
    size_t elemSize = vlaStride ? 0 : elemType ? typeMap_.byteSize(elemType) : 4;
    // Indexing a pointer is rooted at a pointer value (Dynamic, tag-dispatched);
    // indexing an array follows the base's storage to a static memory.
    AddrKind k = addressKind(&expr);

    // #341: a Dynamic element read dispatches on the tag of the pointer it is
    // rooted at.
    if (!needLValue && k.kind == AddrKind::KDynamic && elemType
        && elemType->kind != wvmcc::parser::TypeNode::Kind::Array
        && elemType->kind != wvmcc::parser::TypeNode::Kind::Struct
        && elemType->kind != wvmcc::parser::TypeNode::Kind::Union) {
        emitDynLoad(dynAddressOf(expr), elemType);
        return;
    }

    // Base address (i64). For an array base, take its untagged lvalue address
    // (need_lvalue=true) rather than the tagged decayed pointer; for a pointer
    // base, load the pointer *value* (which carries its own tag).
    emitExpr(*baseE, /*needLValue=*/!baseIsPointer);
    emitExpr(*indexE, false);   // index

    auto idxWasmType = getExprType(*indexE);
    if (idxWasmType == WasmVM::ValueType::i32) {
        emit(WasmVM::Instr::I64_extend_i32_s{});
    }

    if (vlaStride) {
        emitTypeSize(elemType);
        emit(WasmVM::Instr::I64_mul{});
    } else if (elemSize > 1) {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)elemSize});
        emit(WasmVM::Instr::I64_mul{});
    }

    emit(WasmVM::Instr::I64_add{});

    if (!needLValue) {
        // An aggregate element (e.g. the sub-array `m[i]` of an `int[N][M]`, or
        // a struct element of an array-of-struct) does not load in value
        // context — it decays to / yields its own address. Tag that address so
        // an opaque-pointer deref dispatches to the right memory. For a pointer
        // base the address already carries its tag (Dynamic); for an array base
        // apply the base's static tag.
        bool elemIsAggregate = elemType
            && (elemType->kind == wvmcc::parser::TypeNode::Kind::Array
                || elemType->kind == wvmcc::parser::TypeNode::Kind::Struct
                || elemType->kind == wvmcc::parser::TypeNode::Kind::Union);
        if (elemIsAggregate) {
            if (k != AddrKind::Dynamic) emitApplyTag(k);
        } else {
            emitAccessLoad(k, elemType);
        }
    }
}

void FunctionCodegen::emitListInitializer(int baseAddrLocal,
                                          const wvmcc::parser::TypeNodePtr& type,
                                          const wvmcc::parser::InitializerPtr& init,
                                          uint8_t memidx) {
    using namespace wvmcc::parser;
    if (!type || !init || init->kind != Initializer::Kind::List) return;

    auto emitBase = [&](size_t off) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)baseAddrLocal});
        if (off > 0) {
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)off});
            emit(WasmVM::Instr::I64_add{});
        }
    };

    // #197: the members of a struct/union in declaration order, an anonymous
    // struct/union member being one member of its own.
    auto memberSlots = [&](const TypeNodePtr& t) { return typeMap_.getMemberSlots(t); };

    // #182: one aggregate a nested designator chain passed through — the
    // aggregate, its byte offset, and the position (member or element index)
    // of the subobject the chain went on into.
    struct ChainLevel { TypeNodePtr agg; size_t off; size_t pos; };

    // Descend a nested designator chain (`[1].b`, `.m.n`) past the first
    // component (which the cursor logic already consumed): refine the byte
    // offset and subobject type for designators[from..] (6.7.9p7). Each
    // aggregate descended through is appended to `levels`, outermost first.
    auto applyRest = [&](size_t off, TypeNodePtr sub,
                         const std::vector<Designator>& ds, size_t from,
                         std::vector<ChainLevel>& levels)
        -> std::pair<size_t, TypeNodePtr> {
        for (size_t i = from; i < ds.size() && sub; ++i) {
            if (ds[i].kind == Designator::Kind::Index
                && sub->kind == TypeNode::Kind::Array && sub->element
                && ds[i].index.has_value()) {
                auto v = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(*ds[i].index);
                size_t k = (v.has_value() && *v >= 0) ? (size_t)*v : 0;
                levels.push_back({sub, off, k});
                off += k * typeMap_.byteSize(sub->element);
                sub = sub->element;
            } else if (ds[i].kind == Designator::Kind::Member
                       && (sub->kind == TypeNode::Kind::Struct
                           || sub->kind == TypeNode::Kind::Union)) {
                // #197: a member of an anonymous member is reached through it,
                // one level per aggregate passed.
                const auto path = typeMap_.findMemberPath(sub, ds[i].member);
                if (path.empty()) { sub = nullptr; break; }
                for (size_t p : path) {
                    const auto slots = memberSlots(sub);
                    levels.push_back({sub, off, p});
                    off += slots[p].offset;
                    sub = slots[p].type;
                }
            } else break;
        }
        return {off, sub};
    };

    // Emit one clause's initializer at (off, subtype): a scalar Expr store or a
    // recursive aggregate init.
    // #208: `bit` is set when the subobject is a bit-field; `off` is then its
    // storage unit, and only the field's bits of the unit are written.
    std::function<void(size_t, const TypeNodePtr&, const InitializerPtr&,
                       const wvmcc::codegen::BitFieldInfo&)> emitInitAt =
        [&](size_t off, const TypeNodePtr& subtype, const InitializerPtr& clInit,
            const wvmcc::codegen::BitFieldInfo& bit) {
        if (!subtype || !clInit) return;
        // #288: a character array member or element initialized by a string
        // literal, braced or not (6.7.9p14, p15): each element gets the
        // literal's element, the terminating null and the rest 0 (none when
        // the array has no room for the null). Before, the string was stored
        // as the value of element 0: the low byte of its address.
        if (const auto* sl = stringForCharArray(subtype, clInit, typeMap_)) {
            const size_t es = (size_t)sl->elemSize;
            const size_t n = typeMap_.byteSize(subtype) / es;
            for (size_t i = 0; i < n; ++i) {
                emitBase(off + i * es);
                emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)sl->element(i)});
                emit(typeMap_.makeStore(subtype->element, memidx));
            }
            return;
        }
        if (clInit->kind == Initializer::Kind::Expr && clInit->expr && bit.isBitfield) {
            // #208: read-modify-write of the storage unit, as an assignment to
            // the bit-field does (emitAssignExpr): the value converted to the
            // field type (0/1 for _Bool), cut to the field's width, shifted to
            // its place; the unit's other bits are kept. This repeats that
            // logic rather than sharing it, to leave the assignment path as it
            // is in this change.
            const bool isI64 = typeMap_.toWasmType(subtype) == WasmVM::ValueType::i64;
            const auto vt = isI64 ? WasmVM::ValueType::i64 : WasmVM::ValueType::i32;
            int addrTmp = allocRawLocal(WasmVM::ValueType::i64);
            emitBase(off);
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)addrTmp});
            int fieldTmp = allocRawLocal(vt);
            emitExpr(clInit->expr);
            // #233: a _Bool field gets 0/1 from the value itself.
            emitScalarConversion(this, typeMap_, getExprType(clInit->expr), subtype,
                                 typeMap_.toWasmType(subtype),
                                 typeMap_.isUnsignedScalarInteger(getExprTypeNode(clInit->expr)));
            const unsigned w = bit.bitWidth;
            if (isI64) {
                const unsigned long long mask = (w < 64) ? ((1ull << w) - 1) : ~0ull;
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)mask});
                emit(WasmVM::Instr::I64_and{});
                emit(WasmVM::Instr::Local_set{(WasmVM::index_t)fieldTmp});
                // [addr, (old & ~(mask << off)) | (field << off)] -> store
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrTmp});
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrTmp});
                emit(typeMap_.makeLoad(subtype, memidx));
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)~(mask << bit.bitOffset)});
                emit(WasmVM::Instr::I64_and{});
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)fieldTmp});
                if (bit.bitOffset) { emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)bit.bitOffset}); emit(WasmVM::Instr::I64_shl{}); }
                emit(WasmVM::Instr::I64_or{});
            } else {
                const unsigned mask = (w < 32) ? ((1u << w) - 1u) : ~0u;
                emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)mask});
                emit(WasmVM::Instr::I32_and{});
                emit(WasmVM::Instr::Local_set{(WasmVM::index_t)fieldTmp});
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrTmp});
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrTmp});
                emit(typeMap_.makeLoad(subtype, memidx));
                emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)~(mask << bit.bitOffset)});
                emit(WasmVM::Instr::I32_and{});
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)fieldTmp});
                if (bit.bitOffset) { emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)bit.bitOffset}); emit(WasmVM::Instr::I32_shl{}); }
                emit(WasmVM::Instr::I32_or{});
            }
            emit(typeMap_.makeStore(subtype, memidx));
            return;
        }
        if (clInit->kind == Initializer::Kind::Expr && clInit->expr) {
            emitBase(off);
            emitExpr(clInit->expr);
            // Convert to the target type (as by assignment) so e.g. literal `0`
            // (i32) into a pointer/long member (i64) extends rather than
            // type-mismatching the store.
            emitScalarConversion(this, typeMap_, getExprType(clInit->expr), subtype,
                                 typeMap_.toWasmType(subtype),
                                 typeMap_.isUnsignedScalarInteger(getExprTypeNode(clInit->expr)));
            emit(typeMap_.makeStore(subtype, memidx));
        } else if (clInit->kind == Initializer::Kind::List) {
            const bool aggregateTarget = subtype->kind == TypeNode::Kind::Array
                || ((subtype->kind == TypeNode::Kind::Struct
                     || subtype->kind == TypeNode::Kind::Union) && subtype->su);
            if (!aggregateTarget) {
                // #188: the initializer for a scalar may be enclosed in braces
                // (6.7.9p11), `{ 2 }`; it initializes from its first clause.
                // emitListInitializer handles only aggregates and would write
                // nothing.
                if (!clInit->clauses.empty())
                    emitInitAt(off, subtype, clInit->clauses.front().init, bit);
                return;
            }
            int subAddr = allocRawLocal(WasmVM::ValueType::i64);
            emitBase(off);
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)subAddr});
            emitListInitializer(subAddr, subtype, clInit, memidx);
        }
    };

    auto isAggregate = [](const TypeNodePtr& t) {
        return t && (t->kind == TypeNode::Kind::Array
                     || ((t->kind == TypeNode::Kind::Struct
                          || t->kind == TypeNode::Kind::Union) && t->su));
    };

    // Flatten the undesignated scalar clauses of `init->clauses` (from *ci) into
    // the leaves of aggregate (or scalar) `t` at byte `off`, advancing `ci`
    // (6.7.9p17-p20: a non-braced initializer list fills subobjects in order,
    // the "current object" descending into nested aggregates). A braced clause
    // met on the way initializes the current subobject, scalar or aggregate
    // (6.7.9p17, p20; #188). Stops at a designator, which resets to the
    // enclosing object and is handled by the top-level loops below.
    // #208: `bit` as for emitInitAt, for a bit-field leaf.
    std::function<void(const TypeNodePtr&, size_t, size_t&,
                       const wvmcc::codegen::BitFieldInfo&)> fillLeaves;
    // #207: the clause whose designator the top-level loops below have just
    // applied (`.in = 1, 2` with `in` an aggregate). Its value is the first
    // to flatten into that member, so it must not stop the fill; any later
    // designator still does. npos when no such clause is being filled.
    size_t designatedCi = std::string::npos;
    // The aggregate part of fillLeaves, starting at member/element `start`
    // rather than 0. #182 also uses it to continue after a nested designator.
    std::function<void(const TypeNodePtr&, size_t, size_t, size_t&)> fillFrom =
        [&](const TypeNodePtr& t, size_t off, size_t start, size_t& ci) {
            auto stop = [&](size_t i) {
                return !init->clauses[i].designators.empty() && i != designatedCi;
            };
            if (t->kind == TypeNode::Kind::Array && t->element) {
                size_t esz = typeMap_.byteSize(t->element);
                size_t n = esz ? typeMap_.byteSize(t) / esz : 0;
                for (size_t i = start; i < n && ci < init->clauses.size(); ++i) {
                    if (stop(ci)) break;
                    fillLeaves(t->element, off + i * esz, ci, wvmcc::codegen::BitFieldInfo{});
                }
            } else { // struct / union
                // A union initializes one member only (6.7.9p17), so there is
                // no member after the first to continue into.
                if (t->kind == TypeNode::Kind::Union && start > 0) return;
                const auto slots = memberSlots(t);
                for (size_t m = start; m < slots.size(); ++m) {
                    if (ci >= init->clauses.size() || stop(ci)) return;
                    fillLeaves(slots[m].type, off + slots[m].offset, ci, slots[m].bit);
                    if (t->kind == TypeNode::Kind::Union) return; // one member only
                }
            }
        };
    fillLeaves = [&](const TypeNodePtr& t, size_t off, size_t& ci,
                     const wvmcc::codegen::BitFieldInfo& bit) {
            if (!t || ci >= init->clauses.size()) return;
            const auto& cl = init->clauses[ci];
            if (cl.init && cl.init->kind == Initializer::Kind::List) {
                emitInitAt(off, t, cl.init, bit);  // #188: braces fill this subobject
                ++ci;
                return;
            }
            // #288: a string literal for a character array is the whole
            // array's initializer (6.7.9p14), not the value of its element 0.
            if (stringForCharArray(t, cl.init, typeMap_)) {
                emitInitAt(off, t, cl.init, bit);
                ++ci;
                return;
            }
            if (!isAggregate(t)) {            // scalar leaf: consume one clause
                emitInitAt(off, t, init->clauses[ci].init, bit);
                ++ci;
                return;
            }
            fillFrom(t, off, 0, ci);
        };

    // #207: the member or element is an aggregate with no elements (an empty
    // struct), so no leaf took the value and the loops below would read the
    // same clause forever. Reject it as host cc does, and move past it.
    auto noLeafInitializer = [&](const InitClause& cl, size_t& ci) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: initializer for aggregate with no elements requires explicit braces";   // #317: Semantic::checkEmptyAggregateInit
        if (cl.init && cl.init->expr) d.span = cl.init->expr->span;
        else if (cl.init) d.span = cl.init->span;
        diagnostics_.push_back(std::move(d));
        ++ci;
    };

    // #182: after a clause with a nested designator (`.m.n`, `[i][j]`),
    // undesignated clauses continue with the subobject after the designated one
    // (6.7.9p17) — inside the innermost aggregate the chain went through first,
    // then outward level by level. The top-level loops below advance their own
    // cursor afterwards, so the outermost level is theirs.
    // #208: the bit-field placement of the subobject a designator chain ended
    // at — the member the last level selected — or `whole` when the chain has
    // no level (the clause's own member/element is the subobject).
    auto bitOfChain = [&](const std::vector<ChainLevel>& levels,
                          const wvmcc::codegen::BitFieldInfo& whole) {
        if (levels.empty()) return whole;
        const auto& L = levels.back();
        if (L.agg && (L.agg->kind == TypeNode::Kind::Struct
                      || L.agg->kind == TypeNode::Kind::Union)) {
            const auto slots = memberSlots(L.agg);
            if (L.pos < slots.size()) return slots[L.pos].bit;
        }
        return wvmcc::codegen::BitFieldInfo{};
    };
    auto continueAfterChain = [&](const std::vector<ChainLevel>& levels, size_t& ci) {
        for (size_t L = levels.size(); L-- > 0;) {
            if (ci >= init->clauses.size()) return;
            // #188: a braced clause continues too; only a designator stops.
            if (!init->clauses[ci].designators.empty()) return;
            fillFrom(levels[L].agg, levels[L].off, levels[L].pos + 1, ci);
        }
    };

    if ((type->kind == TypeNode::Kind::Struct || type->kind == TypeNode::Kind::Union) && type->su) {
        // Members in declaration order (#197: an anonymous member is one of
        // them). getMemberSlots names a member by `declaratorName`, which walks
        // to the identifier: reading `sd.declarator->id.name` finds only
        // *Identifier* declarators, so every array and pointer member would be
        // missing, and the cursor below would run off the end of `fields` and
        // silently drop its initializer.
        const auto fields = memberSlots(type);

        // Clause-driven forward pass with a field cursor (6.7.9p17-p19): a
        // `.member` designator repositions the cursor to that field; every
        // clause writes the cursor's field and advances it. An undesignated
        // clause after `.b` continues at the field *after* b (continuation), a
        // second designator for the same field overwrites the first (last write
        // wins), and an undesignated scalar against an aggregate member flattens
        // into it (consuming subsequent clauses).
        size_t fi = 0, ci = 0;
        while (ci < init->clauses.size()) {
            const auto& cl = init->clauses[ci];
            // #197: a designator for a member of an anonymous member selects
            // the anonymous member here and descends into it below.
            std::vector<size_t> path;
            if (!cl.designators.empty()
                && cl.designators[0].kind == Designator::Kind::Member) {
                path = typeMap_.findMemberPath(type, cl.designators[0].member);
                if (!path.empty()) fi = path.front();
            }
            if (fi >= fields.size() || !cl.init) { ++fi; ++ci; continue; }

            size_t fieldOff = fields[fi].offset;
            TypeNodePtr fieldType = fields[fi].type;
            std::vector<ChainLevel> levels;
            for (size_t k = 1; k < path.size() && fieldType; ++k) {
                const auto inner = memberSlots(fieldType);
                levels.push_back({fieldType, fieldOff, path[k]});
                fieldOff += inner[path[k]].offset;
                fieldType = inner[path[k]].type;
            }
            // A nested designator (`.m.n`) descends into the member.
            auto [off, sub] = applyRest(fieldOff, fieldType, cl.designators, 1, levels);
            if (cl.init->kind == Initializer::Kind::List || !isAggregate(sub)) {
                emitInitAt(off, sub, cl.init, bitOfChain(levels, fields[fi].bit));
                ++ci;
            } else {
                designatedCi = ci;           // #207: this clause starts the fill
                const size_t before = ci;
                fillLeaves(sub, off, ci, wvmcc::codegen::BitFieldInfo{});    // flatten scalars into the member
                designatedCi = std::string::npos;
                if (ci == before) noLeafInitializer(cl, ci);
            }
            continueAfterChain(levels, ci);
            ++fi;
        }
    } else if (type->kind == TypeNode::Kind::Array && type->element) {
        size_t elemSize = typeMap_.byteSize(type->element);
        size_t curIdx = 0, ci = 0;
        while (ci < init->clauses.size()) {
            const auto& cl = init->clauses[ci];
            if (!cl.designators.empty()
                && cl.designators[0].kind == Designator::Kind::Index
                && cl.designators[0].index.has_value()) {
                auto v = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(*cl.designators[0].index);
                if (v.has_value() && *v >= 0) curIdx = (size_t)*v;
            }
            if (!cl.init) { ++curIdx; ++ci; continue; }

            // A nested designator chain (`[k].m`, `[k][j]`) descends into the
            // element at curIdx.
            std::vector<ChainLevel> levels;
            auto [off, sub] = applyRest(curIdx * elemSize, type->element, cl.designators, 1, levels);
            if (cl.init->kind == Initializer::Kind::List || !isAggregate(sub)) {
                emitInitAt(off, sub, cl.init, bitOfChain(levels, wvmcc::codegen::BitFieldInfo{}));
                ++ci;
            } else {
                designatedCi = ci;           // #207: this clause starts the fill
                const size_t before = ci;
                fillLeaves(sub, off, ci, wvmcc::codegen::BitFieldInfo{});    // flatten scalars into the element
                designatedCi = std::string::npos;
                if (ci == before) noLeafInitializer(cl, ci);
            }
            continueAfterChain(levels, ci);
            ++curIdx;
        }
    }
}

void FunctionCodegen::emitCompoundLiteralExpr(const wvmcc::parser::CompoundLiteral& expr, bool needLValue) {
    if (!expr.type) {
        emitUnimplemented("internal error: compound literal missing type", expr.span);   // #324
        return;
    }
    // #295: a pointer-to-VLA literal's bounds are evaluated where it is reached.
    if (isVmType(expr.type)) {
        emitVlaBounds(expr.type);
        emitVlaSizeChecks(expr.type, /*pushTop=*/false);
    }

    // Complete an unknown-size array literal `(int[]){…}` from its initializer
    // (6.7.9p22): the largest designated index + 1, else the clause count. The
    // frame allocation below needs a concrete size.
    if (expr.type->kind == wvmcc::parser::TypeNode::Kind::Array
        && !expr.type->sizeExpr.has_value()
        && expr.init && expr.init->kind == wvmcc::parser::Initializer::Kind::List) {
        long long cursor = 0, maxLen = 0;
        for (const auto& cl : expr.init->clauses) {
            if (!cl.designators.empty()
                && cl.designators.front().kind == wvmcc::parser::Designator::Kind::Index
                && cl.designators.front().index) {
                auto vi = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(
                    cl.designators.front().index.value());
                if (vi.has_value()) cursor = *vi;
            }
            cursor += 1;
            if (cursor > maxLen) maxLen = cursor;
        }
        auto il = std::make_shared<wvmcc::parser::IntegerLiteral>();
        il->kind = wvmcc::parser::Expr::Kind::Integer;
        il->value = maxLen;
        il->raw = std::to_string(maxLen);
        expr.type->sizeExpr = il;
    }

    size_t size  = typeMap_.byteSize(expr.type);
    size_t align = typeMap_.byteAlignment(expr.type);

    if (framePointerLocal_ == -1) {
        framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);
    }
    noteFrameAlignment(align);   // #169
    if (align > 1) frameSize_ = (frameSize_ + align - 1) & ~(align - 1);
    size_t bufOff = frameSize_;
    frameSize_ += size;
    frameObjects_.push_back({bufOff, size});   // #13

    // Compute and stash temp address: fp + bufOff
    int addrLocal = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)bufOff});
    emit(WasmVM::Instr::I64_add{});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)addrLocal});

    bool isList = expr.init && expr.init->kind == wvmcc::parser::Initializer::Kind::List;
    bool isAggregate = expr.type->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || expr.type->kind == wvmcc::parser::TypeNode::Kind::Union
                    || expr.type->kind == wvmcc::parser::TypeNode::Kind::Array;

    if (isList && isAggregate) {
        // Struct/union/array list initializer: reuse the shared aggregate
        // initializer (handles fields/elements, member/index designators, and
        // nested aggregates). The frame object lives in mem[1] (memidx 1).
        // #223: the members the list leaves out are zero (6.7.9p21).
        emitZeroFill(addrLocal, /*memidx=*/1, typeMap_.byteSize(expr.type));
        emitListInitializer(addrLocal, expr.type, expr.init, /*memidx=*/1);
    } else if (isList) {
        // Scalar list initializer: use first clause only
        if (!expr.init->clauses.empty()) {
            const auto& cl = expr.init->clauses[0];
            if (cl.init && cl.init->kind == wvmcc::parser::Initializer::Kind::Expr && cl.init->expr) {
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrLocal});
                emitExpr(cl.init->expr);
                emitScalarConversion(this, typeMap_, getExprType(cl.init->expr), expr.type,
                                     typeMap_.toWasmType(expr.type),
                                     typeMap_.isUnsignedScalarInteger(getExprTypeNode(cl.init->expr)));
                emit(typeMap_.makeStore(expr.type, 1));
            }
        }
    } else if (expr.init && expr.init->kind == wvmcc::parser::Initializer::Kind::Expr && expr.init->expr
               && expr.type->kind == wvmcc::parser::TypeNode::Kind::Array && expr.type->element
               && expr.init->expr->kind == wvmcc::parser::Expr::Kind::String
               && typeMap_.byteSize(expr.type->element) == (size_t)static_cast<const wvmcc::parser::StringLiteral&>(
                      *expr.init->expr).elemSize) {
        // #235: `(char[]){ "abc" }` — sema gives it the string as its
        // initializer (6.7.9p14). Copy the literal's elements, NUL included,
        // as a block-scope `char s[] = "abc"` does; the rest are zero.
        const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(*expr.init->expr);
        size_t es = (size_t)sl.elemSize;
        size_t arrLen = typeMap_.byteSize(expr.type) / es;
        for (size_t i = 0; i < arrLen; ++i) {
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrLocal});
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(i * es)});
            emit(WasmVM::Instr::I64_add{});
            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)sl.element(i)});
            emit(typeMap_.makeStore(expr.type->element, 1));
        }
    } else if (expr.init && expr.init->kind == wvmcc::parser::Initializer::Kind::Expr && expr.init->expr) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrLocal});
        emitExpr(expr.init->expr);
        emit(typeMap_.makeStore(expr.type, 1));
    }

    // Leave the object's frame address on the stack. In lvalue context (`&`,
    // member/index access) this untagged mem[1] address is consumed directly.
    // In value context the object undergoes the usual conversions:
    //   - array  → decays to a pointer *value*, tagged mem[1] so it derefs
    //              correctly through an opaque pointer (`int *p = (int[]){…};`);
    //   - scalar → lvalue conversion loads the value (`int x = (int){42};`),
    //              else the i64 address would mismatch the expected scalar;
    //   - struct/union → its "value" is its address in this ABI (left as-is).
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrLocal});
    if (!needLValue) {
        using TK = wvmcc::parser::TypeNode::Kind;
        if (expr.type->kind == TK::Array) {
            emitApplyTag(AddrKind::Mem1);
        } else if (expr.type->kind != TK::Struct && expr.type->kind != TK::Union) {
            emit(typeMap_.makeLoad(expr.type, 1));
        }
    }
}

void FunctionCodegen::emitStmt(const wvmcc::parser::StmtPtr& stmt) {
    if (!stmt) return;

    using K = wvmcc::parser::Stmt::Kind;
    switch (stmt->kind) {
    case K::Return:
        emitReturnStmt(static_cast<const wvmcc::parser::ReturnStmt&>(*stmt));
        break;
    case K::Expr:
        emitExprStmt(static_cast<const wvmcc::parser::ExprStmt&>(*stmt));
        break;
    case K::Compound:
        emitCompoundStmt(static_cast<const wvmcc::parser::CompoundStmt&>(*stmt));
        break;
    case K::If:
        emitIfStmt(static_cast<const wvmcc::parser::IfStmt&>(*stmt));
        break;
    case K::While:
        emitWhileStmt(static_cast<const wvmcc::parser::WhileStmt&>(*stmt));
        break;
    case K::For:
        emitForStmt(static_cast<const wvmcc::parser::ForStmt&>(*stmt));
        break;
    case K::DoWhile:
        emitDoWhileStmt(static_cast<const wvmcc::parser::DoWhileStmt&>(*stmt));
        break;
    case K::Switch:
        emitSwitchStmt(static_cast<const wvmcc::parser::SwitchStmt&>(*stmt));
        break;
    case K::Break:
        emitBreakStmt(static_cast<const wvmcc::parser::BreakStmt&>(*stmt));
        break;
    case K::Continue:
        emitContinueStmt(static_cast<const wvmcc::parser::ContinueStmt&>(*stmt));
        break;
    case K::Goto:
        emitGotoStmt(static_cast<const wvmcc::parser::GotoStmt&>(*stmt));
        break;
    case K::Label:
        emitLabelStmt(static_cast<const wvmcc::parser::LabelStmt&>(*stmt));
        break;
    case K::Case:
    case K::Default:
        // #167: a case/default nested inside a statement of its switch body is
        // an entry target; consume the pending target on arrival, as a label
        // does (emitLabelStmt). Direct items of the switch body never get
        // here: emitSwitchStmt lowers them to segment boundaries.
        if (auto it = nestedCaseLabel_.find(stmt.get()); it != nestedCaseLabel_.end()) {
            int t = ensureGotoTargetLocal();
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)t});
            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)idOf(it->second)});
            emit(WasmVM::Instr::I32_eq{});
            emit(WasmVM::Instr::If{std::nullopt});
            emit(WasmVM::Instr::I32_const{0});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)t});
            emit(WasmVM::Instr::End{});
        }
        // Otherwise a stray case/default outside a switch: emit body only.
        if (stmt->kind == K::Case) {
            emitStmt(static_cast<const wvmcc::parser::CaseStmt&>(*stmt).stmt);
        } else {
            emitStmt(static_cast<const wvmcc::parser::DefaultStmt&>(*stmt).stmt);
        }
        break;
    case K::Empty:
        break;
    default:
        emitUnimplemented("internal error: unhandled statement kind " + std::to_string((int)stmt->kind), stmt->span);   // #324
        break;
    }
}

// Walk a (possibly nested) declarator and extract the bound identifier.
static std::string declaratorBoundName(const wvmcc::parser::DeclaratorPtr& d) {
    auto cur = d;
    while (cur) {
        if (!cur->id.name.empty()) return cur->id.name;
        if (cur->inner.has_value()) cur = *cur->inner;
        else break;
    }
    return std::string();
}

namespace {
using VlaStack = std::vector<const wvmcc::parser::Declaration*>;
using VlaAtLabel = std::unordered_map<std::string, VlaStack>;
// #295 D7: the VLAs in scope at a point (allocatesVla). They are released when
// execution leaves their scope, and emitGotoStmt compares their prefixes entry
// by entry. (#317: the scan of identifiers of variably modified type that no
// jump may enter, #297, is Semantic::checkJumpsIntoVmScope.)
struct VlaScopes {
    VlaStack release;
};
struct VlaScan {
    VlaAtLabel& atLabel;                   // release stack at each label
    bool anyVla = false;                   // the function declares a VLA (#298)
    // Whether a declaration allocates a VLA (allocatesVla on its type).
    std::function<bool(const wvmcc::parser::Declaration&)> allocates;
};
void scanVlaDecl(const wvmcc::parser::Declaration& d, VlaScopes& st, VlaScan& sc) {
    if (sc.allocates(d)) { st.release.push_back(&d); sc.anyVla = true; }
}
void scanVlaStmt(const wvmcc::parser::StmtPtr& s, VlaScopes& st, VlaScan& sc);
void scanVlaItems(const std::vector<wvmcc::parser::BlockItemPtr>& items, VlaScopes& st, VlaScan& sc) {
    const size_t markR = st.release.size();
    for (const auto& bi : items) {
        if (!bi) continue;
        if (auto dp = std::get_if<wvmcc::parser::DeclarationPtr>(&bi->item)) {
            if (*dp) scanVlaDecl(**dp, st, sc);
        } else if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&bi->item)) {
            scanVlaStmt(*sp, st, sc);
        }
    }
    st.release.resize(markR);
}
void scanVlaStmt(const wvmcc::parser::StmtPtr& s, VlaScopes& st, VlaScan& sc) {
    using namespace wvmcc::parser;
    using K = Stmt::Kind;
    if (!s) return;
    switch (s->kind) {
    case K::Compound: scanVlaItems(static_cast<const CompoundStmt&>(*s).items, st, sc); return;
    case K::Label: {
        const auto& ls = static_cast<const LabelStmt&>(*s);
        sc.atLabel[ls.name] = st.release;
        scanVlaStmt(ls.stmt, st, sc);
        return;
    }
    case K::If: {
        const auto& i = static_cast<const IfStmt&>(*s);
        scanVlaStmt(i.thenStmt, st, sc);
        if (i.elseStmt) scanVlaStmt(*i.elseStmt, st, sc);
        return;
    }
    case K::While:   scanVlaStmt(static_cast<const WhileStmt&>(*s).body, st, sc); return;
    case K::DoWhile: scanVlaStmt(static_cast<const DoWhileStmt&>(*s).body, st, sc); return;
    case K::For: {
        // Clause-1 declarations are in scope in the body (6.8.5p5).
        const auto& f = static_cast<const ForStmt&>(*s);
        const size_t markR = st.release.size();
        for (const auto& bi : f.init)
            if (bi)
                if (auto dp = std::get_if<DeclarationPtr>(&bi->item))
                    if (*dp) scanVlaDecl(**dp, st, sc);
        scanVlaStmt(f.body, st, sc);
        st.release.resize(markR);
        return;
    }
    case K::Switch:  scanVlaStmt(static_cast<const SwitchStmt&>(*s).body, st, sc); return;
    case K::Case:    scanVlaStmt(static_cast<const CaseStmt&>(*s).stmt, st, sc); return;
    case K::Default: scanVlaStmt(static_cast<const DefaultStmt&>(*s).stmt, st, sc); return;
    default: return;
    }
}
} // namespace

void FunctionCodegen::analyzeVlaScopes(const std::vector<wvmcc::parser::BlockItemPtr>& body) {
    using namespace wvmcc::parser;
    vlaAtLabel_.clear();
    VlaScopes st;
    VlaScan sc{vlaAtLabel_};
    // The resolved type decides (#295): `int a[3][n]` and, through a
    // typedef, `T x` allocate although their declarator may show no
    // variable bound.
    sc.allocates = [this](const Declaration& d) {
        if (!semantic_)
            return d.declarator && !d.specifiers.hasStorage(StorageClass::Typedef)
                && !d.specifiers.hasStorage(StorageClass::Static)
                && !d.specifiers.hasStorage(StorageClass::ThreadLocal)
                && !d.specifiers.hasStorage(StorageClass::Extern)
                && ConstExprEvaluator::isBlockScopeVLA(d.declarator);
        return d.declarator && allocatesVla(d, semantic_->canonicalTypeRepr(d.specifiers, d.declarator));
    };
    scanVlaItems(body, st, sc);
    declaresVla_ = sc.anyVla;
}

int FunctionCodegen::emitVlaCount(const wvmcc::parser::ExprPtr& bound) {
    emitExpr(bound, false);
    const bool isUnsigned = typeMap_.isUnsignedScalarInteger(getExprTypeNode(bound));
    if (getExprType(bound) == WasmVM::ValueType::i32) {
        if (isUnsigned) emit(WasmVM::Instr::I64_extend_i32_u{});
        else            emit(WasmVM::Instr::I64_extend_i32_s{});
    }
    const int count = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)count});
    // 6.7.6.2p5: the value shall be greater than zero; wvmcc traps otherwise.
    if (isUnsigned) {
        emit(WasmVM::Instr::I64_eqz{});
    } else {
        emit(WasmVM::Instr::I64_const{0});
        emit(WasmVM::Instr::I64_le_s{});
    }
    emit(WasmVM::Instr::If{std::nullopt});
    emit(WasmVM::Instr::Unreachable{});
    emit(WasmVM::Instr::End{});
    return count;
}

void FunctionCodegen::emitVlaBounds(const wvmcc::parser::TypeNodePtr& t0) {
    using TK = wvmcc::parser::TypeNode::Kind;
    auto t = stripQualified(t0);
    if (!t) return;
    if (t->kind == TK::Array) {
        if (hasVariableBound(t) && !vlaCounts_.count(t->sizeExpr->get()))
            vlaCounts_[t->sizeExpr->get()] = emitVlaCount(*t->sizeExpr);
        emitVlaBounds(t->element);
    } else if (t->kind == TK::Pointer) {
        emitVlaBounds(t->pointee);
    }
}

void FunctionCodegen::emitTypeSize(const wvmcc::parser::TypeNodePtr& t0) {
    auto t = stripQualified(t0);
    if (!isVlaType(t)) {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)typeMap_.byteSize(t)});
        return;
    }
    if (hasVariableBound(t)) {
        auto it = vlaCounts_.find(t->sizeExpr->get());
        if (it == vlaCounts_.end()) {
            emitUnimplemented("internal error: the size of a variable length array type was used where its "
                              "bound was not evaluated", (*t->sizeExpr)->span);
            return;
        }
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)it->second});
        emitTypeSize(t->element);
    } else {
        auto k = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(*t->sizeExpr);
        emitTypeSize(t->element);
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(k ? *k : 0)});
    }
    emit(WasmVM::Instr::I64_mul{});
}

void FunctionCodegen::emitVlaArrayBytes(const wvmcc::parser::TypeNodePtr& arr, bool push) {
    // The array layers, outermost first, down to the first non-array element,
    // whose size is a constant.
    std::vector<wvmcc::parser::TypeNodePtr> layers;
    auto cur = stripQualified(arr);
    while (cur && cur->kind == wvmcc::parser::TypeNode::Kind::Array) {
        layers.push_back(cur);
        cur = stripQualified(cur->element);
    }
    uint64_t constBytes = typeMap_.byteSize(cur);
    // A zero-size element makes every product zero, so nothing can overflow.
    const bool check = constBytes > 0;
    int bytesLocal = -1;   // set once the size so far is a run-time value
    auto trapIf = [this]() {
        emit(WasmVM::Instr::If{std::nullopt});
        emit(WasmVM::Instr::Unreachable{});
        emit(WasmVM::Instr::End{});
    };
    for (size_t i = layers.size(); i-- > 0;) {
        const auto& layer = layers[i];
        const bool last = i == 0;
        if (!hasVariableBound(layer)) {
            auto kv = layer->sizeExpr && *layer->sizeExpr
                ? wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(*layer->sizeExpr) : std::nullopt;
            const uint64_t k = (kv && *kv > 0) ? (uint64_t)*kv : 1;
            if (bytesLocal < 0) { constBytes *= k; continue; }
            if (check && k > 1) {   // bytes * k must stay within 2^60
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)bytesLocal});
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(kStackLimit / k)});
                emit(WasmVM::Instr::I64_gt_u{});
                trapIf();
            }
            if (last && !push) return;
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)bytesLocal});
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)k});
            emit(WasmVM::Instr::I64_mul{});
        } else {
            auto it = vlaCounts_.find(layer->sizeExpr->get());
            if (it == vlaCounts_.end()) {
                emitUnimplemented("internal error: the size of a variable length array type was used where its "
                                  "bound was not evaluated", (*layer->sizeExpr)->span);
                return;
            }
            const int count = it->second;
            if (check) {   // count * bytes must stay within 2^60
                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)count});
                if (bytesLocal < 0) {
                    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(kStackLimit / constBytes)});
                } else {
                    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)kStackLimit});
                    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)bytesLocal});
                    emit(WasmVM::Instr::I64_div_u{});
                }
                emit(WasmVM::Instr::I64_gt_u{});
                trapIf();
            }
            if (last && !push) return;
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)count});
            if (bytesLocal < 0) emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)constBytes});
            else                emit(WasmVM::Instr::Local_get{(WasmVM::index_t)bytesLocal});
            emit(WasmVM::Instr::I64_mul{});
        }
        if (last) return;   // the size is on the stack
        if (bytesLocal < 0) bytesLocal = allocRawLocal(WasmVM::ValueType::i64);
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)bytesLocal});
    }
    if (push) emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)constBytes});
}

void FunctionCodegen::emitVlaSizeChecks(const wvmcc::parser::TypeNodePtr& t0, bool pushTop) {
    using TK = wvmcc::parser::TypeNode::Kind;
    auto t = stripQualified(t0);
    if (!t) return;
    if (t->kind == TK::Pointer) { emitVlaSizeChecks(t->pointee, false); return; }
    if (t->kind != TK::Array) return;
    // A pointer below the array layers points to a type with its own size.
    auto el = stripQualified(t->element);
    while (el && el->kind == TK::Array) el = stripQualified(el->element);
    if (el && el->kind == TK::Pointer) emitVlaSizeChecks(el->pointee, false);
    if (isVlaType(t)) emitVlaArrayBytes(t, pushTop);
}

int FunctionCodegen::emitVlaAlloc(int bytesLocal, size_t align) {
    // #300: the array is [base, base + bytes), base = SP aligned up to `align`
    // when that exceeds 8; mem[1] is made to reach its end before SP moves
    // there.
    constexpr WasmVM::index_t kStackPtrIdx = 0;
    const int base = allocRawLocal(WasmVM::ValueType::i64);
    const int end = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Global_get{kStackPtrIdx});
    if (align > kMaxFundamentalAlign) {
        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)align - 1});
        emit(WasmVM::Instr::I64_add{});
        emit(WasmVM::Instr::I64_const{-(WasmVM::i64_t)align});
        emit(WasmVM::Instr::I64_and{});
    }
    emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)base});
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)bytesLocal});
    emit(WasmVM::Instr::I64_add{});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)end});
    emitStackReserve(end);
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)end});
    emit(WasmVM::Instr::Global_set{kStackPtrIdx});
    return base;
}

void FunctionCodegen::emitVlaRestoreTo(size_t depth) {
    if (vlaLive_.size() <= depth) return;
    constexpr WasmVM::index_t kStackPtrIdx = 0;
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)vlaLive_[depth].saveLocal});
    emit(WasmVM::Instr::Global_set{kStackPtrIdx});
}

void FunctionCodegen::emitVlaDeclaration(const wvmcc::parser::DeclarationPtr& v, const std::string& name,
                                         const wvmcc::parser::TypeNodePtr& typeNode) {
    constexpr WasmVM::index_t kStackPtrIdx = 0;
    // 6.2.4p7: the function's epilogue (SP = fp, #300) releases every
    // VLA still live at a return, so the function needs a frame (generate()).
    hasVla_ = true;
    if (framePointerLocal_ == -1) framePointerLocal_ = allocRawLocal(WasmVM::ValueType::i64);

    // SP before the declaration, restored when execution leaves its scope.
    const int save = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::Global_get{kStackPtrIdx});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)save});

    // 6.8p3: the bounds are evaluated each time the declaration is reached,
    // before the identifier's scope begins, outermost first (#295 D4).
    emitVlaBounds(typeNode);
    // #298, #295 D13: an array of more than 2^60 bytes traps. Each multiply of
    // its size is checked before it is done. 2^60 is the first offset a tagged
    // pointer cannot name (kPtrOffMask), and the shadow stack never reaches it
    // (__wvmcc_stack_grow), so neither the byte count, the rounding below, nor
    // base + bytes can wrap. The byte count is left on the stack.
    emitVlaSizeChecks(typeNode, /*pushTop=*/true);
    // Bytes, rounded up to a multiple of 8 so SP stays a multiple of
    // kMaxFundamentalAlign.
    const int bytes = allocRawLocal(WasmVM::ValueType::i64);
    emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(kMaxFundamentalAlign - 1)});
    emit(WasmVM::Instr::I64_add{});
    emit(WasmVM::Instr::I64_const{-(WasmVM::i64_t)kMaxFundamentalAlign});
    emit(WasmVM::Instr::I64_and{});
    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)bytes});

    size_t align = typeMap_.byteAlignment(typeNode->element);
    align = std::max(align, (size_t)std::max(0LL,
        wvmcc::parser::ConstExprEvaluator::declaredAlignment(v->specifiers)));
    const int base = emitVlaAlloc(bytes, align);

    MemoryLocal info;
    info.type = typeNode;
    info.frameOffset = 0;
    info.vlaBaseLocal = base;
    symbolTable_.define(name, info);
    vlaLive_.push_back({v.get(), save});
}

void FunctionCodegen::emitBlockItem(const wvmcc::parser::BlockItemPtr& item) {
    if (!item) return;

    std::visit([this](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, wvmcc::parser::DeclarationPtr>) {
            if (!v || !v->declarator) return;
            std::string name = declaratorBoundName(v->declarator);
            if (name.empty()) return;

            // Prefer Semantic::canonicalTypeRepr (handles pointer-to-function,
            // arrays, etc. AND resolves typedef-named types to their underlying
            // struct/union so member access on locals like `FILE *f` works).
            // Fall back to a hand-built TypeNode for tests that don't wire up a
            // Semantic instance.
            wvmcc::parser::TypeNodePtr typeNode;
            if (semantic_) {
                typeNode = semantic_->canonicalTypeRepr(v->specifiers, v->declarator);
            }
            if (!typeNode) {
                for (const auto& ts : v->specifiers.typeSpecifiers) {
                    if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::Simple
                        && !ts.simple.empty()) {
                        auto node = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                        node->kind = wvmcc::parser::TypeNode::Kind::Builtin;
                        node->simple = ts.simple;
                        typeNode = node;
                        break;
                    } else if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion
                               && ts.su) {
                        auto node = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                        node->kind = (ts.su->kind == wvmcc::parser::StructOrUnionSpecifier::Kind::Struct)
                                     ? wvmcc::parser::TypeNode::Kind::Struct
                                     : wvmcc::parser::TypeNode::Kind::Union;
                        node->su = ts.su;
                        typeNode = node;
                        break;
                    }
                }
                if (typeNode && v->declarator->inner.has_value()
                    && *v->declarator->inner
                    && (*v->declarator->inner)->kind == wvmcc::parser::Declarator::Kind::Pointer) {
                    auto ptrNode = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                    ptrNode->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                    ptrNode->pointee = typeNode;
                    typeNode = ptrNode;
                }
            }

            // Infer an omitted array bound from its initializer (6.7.9p22):
            // `int a[] = {1,2,3}` or `char s[] = "ab"`. Without this the slot is
            // sized to a single element and the initializer stores out of bounds
            // (LANG-6.3.2.1-03). The synthesized bound also feeds sizeof. Done
            // before the static-local branch so block-scope statics are sized too.
            if (typeNode && typeNode->kind == wvmcc::parser::TypeNode::Kind::Array
                && !typeNode->sizeExpr && v->initializer && *v->initializer) {
                using namespace wvmcc::parser;
                const auto& ini = **v->initializer;
                size_t count = 0;
                if (ini.kind == Initializer::Kind::List) {
                    size_t cur = 0;
                    for (const auto& cl : ini.clauses) {
                        if (!cl.designators.empty()
                            && cl.designators[0].kind == Designator::Kind::Index
                            && cl.designators[0].index.has_value()) {
                            auto iv = ConstExprEvaluator::evalIntegerConstantExpr(
                                *cl.designators[0].index);
                            if (iv.has_value() && *iv >= 0) cur = (size_t)*iv;
                        }
                        ++cur;
                        if (cur > count) count = cur;
                    }
                } else if (ini.kind == Initializer::Kind::Expr && ini.expr
                           && ini.expr->kind == Expr::Kind::String) {
                    count = static_cast<const StringLiteral&>(*ini.expr).elementCount() + 1; // #168
                }
                if (count > 0) typeNode->sizeExpr = makeIntLiteralExpr((std::int64_t)count);
            }

            // #295: a typedef of a variably modified type evaluates its bounds
            // each time it is reached (6.8p3), with no object (6.7.8p3); a
            // later use of the typedef-name shares them. It has no storage.
            if (v->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef) && isVmType(typeNode)) {
                emitVlaBounds(typeNode);
                emitVlaSizeChecks(typeNode, /*pushTop=*/false);
                return;
            }

            // #295: the bounds of a variably modified type that is not a VLA
            // type (`int (*p)[n]`, `int (*ps[2])[n]`) are evaluated each time
            // the declaration is reached (6.8p3), also for a static object.
            if (isVmType(typeNode) && !allocatesVla(*v, typeNode)
                && !v->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
                emitVlaBounds(typeNode);
                emitVlaSizeChecks(typeNode, /*pushTop=*/false);
            }

            // Static local: allocate in mem[0] and emit a one-time init guard.
            bool isStatic = v->specifiers.hasStorage(wvmcc::parser::StorageClass::Static);
            if (isStatic && moduleCg_) {
                size_t size  = typeMap_.byteSize(typeNode);
                size_t align = typeMap_.byteAlignment(typeNode);
                if (size == 0) size = 4;
                if (align == 0) align = 4;
                // #169: a declared _Alignas raises the placement alignment.
                align = std::max(align, (size_t)std::max(0LL,
                    wvmcc::parser::ConstExprEvaluator::declaredAlignment(v->specifiers)));
                size_t addr = moduleCg_->allocateStaticStorage(size, align);

                GlobalMem gm;
                gm.type = typeNode;
                gm.dataSegmentIndex = -1;
                gm.address = addr;
                symbolTable_.define(name, gm);

                if (v->initializer && *v->initializer) {
                    // Prefer a load-time active data segment — exactly how a
                    // file-scope object is emitted. A block-scope static's
                    // initializer must be constant (6.7.9p4), so this is always
                    // observably correct, and unlike a runtime store-loop the
                    // object is then tracked and rebased by the linker (the loop
                    // form under-reports the object's extent and desyncs its
                    // read/write addresses across TUs — breaking e.g. a 4 KiB
                    // `static char s[]` once libc is linked). Fall back to the
                    // runtime init only when the initializer is not encodable.
                    if (moduleCg_->emitStaticInitSegment(addr, size, /*memidx=*/0,
                                                         typeNode, *v->initializer, name)) {
                        return;
                    }
                    WasmVM::index_t guard = moduleCg_->allocateGuardGlobal(
                        currentFunctionName_ + "." + name + ".guard");
                    // if (!guard) { <init>; guard = 1; }
                    emit(WasmVM::Instr::Global_get{guard});
                    emit(WasmVM::Instr::I32_eqz{});
                    emit(WasmVM::Instr::If{std::nullopt});
                    bool isArrayInit = typeNode
                        && typeNode->kind == wvmcc::parser::TypeNode::Kind::Array;
                    if ((*v->initializer)->kind == wvmcc::parser::Initializer::Kind::Expr
                        && (*v->initializer)->expr
                        && isArrayInit
                        && typeNode->element
                        && (*v->initializer)->expr->kind == wvmcc::parser::Expr::Kind::String
                        && typeMap_.byteSize(typeNode->element) == (size_t)static_cast<const wvmcc::parser::StringLiteral&>(
                               *(*v->initializer)->expr).elemSize) {
                        // `static char s[] = "abc"` (6.7.9p14): copy the literal's
                        // elements (incl. the terminating NUL) into the static
                        // storage, zero-filling any trailing elements — a scalar
                        // makeStore would otherwise store the decayed pointer, not
                        // the chars. #168: a u""/U""/L"" literal initializes a
                        // char16_t/char32_t/wchar_t array element by element.
                        const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(
                            *(*v->initializer)->expr);
                        size_t es = (size_t)sl.elemSize;
                        size_t arrLen = typeMap_.byteSize(typeNode) / es;
                        for (size_t i = 0; i < arrLen; ++i) {
                            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(addr + i * es)});
                            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)sl.element(i)});
                            emit(typeMap_.makeStore(typeNode->element, 0));
                        }
                    } else if ((*v->initializer)->kind == wvmcc::parser::Initializer::Kind::Expr
                        && (*v->initializer)->expr) {
                        const auto& srcExpr = (*v->initializer)->expr;
                        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)addr});
                        emitExpr(srcExpr);
                        // #231: convert a scalar initializer to the object's
                        // type before the store, as the automatic-object path
                        // below does. A struct/union/array initializer is left
                        // as it was.
                        const bool isAggregateInit = typeNode
                            && (typeNode->kind == wvmcc::parser::TypeNode::Kind::Struct
                                || typeNode->kind == wvmcc::parser::TypeNode::Kind::Union
                                || typeNode->kind == wvmcc::parser::TypeNode::Kind::Array);
                        // A _Bool object gets 0 or 1 from the value itself
                        // (emitScalarConversion, #233), as in the automatic path.
                        if (!isAggregateInit)
                            emitScalarConversion(this, typeMap_, getExprType(srcExpr), typeNode,
                                                 typeMap_.toWasmType(typeNode),
                                                 typeMap_.isUnsignedScalarInteger(getExprTypeNode(srcExpr)));
                        emit(typeMap_.makeStore(typeNode, 0));
                    } else if ((*v->initializer)->kind == wvmcc::parser::Initializer::Kind::List) {
                        int baseAddr = allocRawLocal(WasmVM::ValueType::i64);
                        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)addr});
                        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)baseAddr});
                        emitListInitializer(baseAddr, typeNode, *v->initializer, 0);
                    }
                    emit(WasmVM::Instr::I32_const{1});
                    emit(WasmVM::Instr::Global_set{guard});
                    emit(WasmVM::Instr::End{});
                }
                return;
            }

            // Block-scope `extern` (6.2.2p4): a reference, not a definition. It
            // keeps the linkage of any prior visible declaration, so when the
            // identifier already resolves — e.g. to a file-scope static/global —
            // reuse that object instead of allocating a shadowing local that
            // would read as an uninitialized fresh variable (LANG-6.2.2-02).
            bool isExtern = v->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern);
            if (isExtern && !(v->initializer && *v->initializer)
                && symbolTable_.lookup(name).has_value()) {
                return;
            }

            // #294: a block-scope VLA is allocated on the shadow stack.
            if (allocatesVla(*v, typeNode)) {
                emitVlaDeclaration(v, name, typeNode);
                return;
            }

            bool isAddrTaken = isAddressTakenDecl(v.get(), name);
            // Struct/union/array variables are always memory-resident.
            bool isAggregateType = typeNode
                && (typeNode->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || typeNode->kind == wvmcc::parser::TypeNode::Kind::Union
                    || typeNode->kind == wvmcc::parser::TypeNode::Kind::Array);
            // #169: a declared _Alignas stricter than the type's alignment. It only
            // matters for a memory-resident object (a Wasm local has no address).
            const size_t declAlign = (size_t)std::max(0LL,
                wvmcc::parser::ConstExprEvaluator::declaredAlignment(v->specifiers));
            const size_t typeAlign = typeNode ? typeMap_.byteAlignment(typeNode) : 1;
            int slotOrOffset = allocLocal(typeNode, isAddrTaken || isAggregateType,
                                          declAlign > typeAlign ? declAlign : 0);

            if (isAddrTaken || isAggregateType) {
                MemoryLocal info;
                info.type = typeNode;
                info.frameOffset = (size_t)slotOrOffset;
                symbolTable_.define(name, info);

                if (v->initializer && *v->initializer) {
                    if ((*v->initializer)->kind == wvmcc::parser::Initializer::Kind::Expr
                        && (*v->initializer)->expr
                        && typeNode->kind == wvmcc::parser::TypeNode::Kind::Array
                        && typeNode->element
                        && (*v->initializer)->expr->kind == wvmcc::parser::Expr::Kind::String
                        && typeMap_.byteSize(typeNode->element) == (size_t)static_cast<const wvmcc::parser::StringLiteral&>(
                               *(*v->initializer)->expr).elemSize) {
                        // `char s[] = "abc"` (6.7.9p14): copy the literal's elements
                        // (including the terminating NUL) element-by-element into
                        // the array slot rather than storing the decayed pointer.
                        // Any trailing elements of a larger array are zeroed.
                        // #168: a u""/U""/L"" literal initializes a char16_t/
                        // char32_t/wchar_t array element by element.
                        const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(
                            *(*v->initializer)->expr);
                        size_t es = (size_t)sl.elemSize;
                        size_t arrLen = typeMap_.byteSize(typeNode) / es;
                        for (size_t i = 0; i < arrLen; ++i) {
                            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(info.frameOffset + i * es)});
                            emit(WasmVM::Instr::I64_add{});
                            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)sl.element(i)});
                            emit(typeMap_.makeStore(typeNode->element, 1));
                        }
                    } else if ((*v->initializer)->kind == wvmcc::parser::Initializer::Kind::Expr
                        && (*v->initializer)->expr) {
                        const auto& srcExpr = (*v->initializer)->expr;
                        if (isAggregateType) {
                            // Aggregate copy-initialization (`struct q = <rvalue>;`,
                            // incl. a struct/array compound literal): the source
                            // expression yields the object's address; copy its
                            // bytes into this frame slot. (A scalar makeStore here
                            // would store the *address*, not the value.)
                            const CopySide src = emitCopySide(srcExpr);
                            int dstAddr = allocRawLocal(WasmVM::ValueType::i64);
                            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)info.frameOffset});
                            emit(WasmVM::Instr::I64_add{});
                            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)dstAddr});
                            CopySide dst{AddrKind::Mem1};
                            dst.local = dstAddr;
                            emitAggregateCopy(dst, src, typeMap_.byteSize(typeNode));
                        } else {
                            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)info.frameOffset});
                            emit(WasmVM::Instr::I64_add{});
                            emitExpr(srcExpr);
                            // Convert the initializer to the slot's declared type
                            // before the store (e.g. the literal 0 — i32 — into an
                            // i64 pointer slot), mirroring the scalar (non-address-
                            // taken) and general-assignment paths.
                            emitScalarConversion(this, typeMap_, getExprType(srcExpr), typeNode,
                                                 typeMap_.toWasmType(typeNode),
                                                 typeMap_.isUnsignedScalarInteger(getExprTypeNode(srcExpr)));
                            emit(typeMap_.makeStore(typeNode, 1));
                        }
                    } else if (!isAggregateType
                               && (*v->initializer)->kind == wvmcc::parser::Initializer::Kind::List
                               && (*v->initializer)->clauses.size() == 1
                               && (*v->initializer)->clauses[0].designators.empty()
                               && (*v->initializer)->clauses[0].init
                               && (*v->initializer)->clauses[0].init->kind == wvmcc::parser::Initializer::Kind::Expr
                               && (*v->initializer)->clauses[0].init->expr) {
                        // #286: a braced scalar initializer `int x = {5};`
                        // (6.7.9p11), address taken. Unwrap the one level of
                        // braces as the non-address-taken path below does, and
                        // store as the unbraced path above does.
                        // emitListInitializer handles only aggregates and would
                        // write nothing.
                        const auto& srcExpr = (*v->initializer)->clauses[0].init->expr;
                        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)info.frameOffset});
                        emit(WasmVM::Instr::I64_add{});
                        emitExpr(srcExpr);
                        emitScalarConversion(this, typeMap_, getExprType(srcExpr), typeNode,
                                             typeMap_.toWasmType(typeNode),
                                             typeMap_.isUnsignedScalarInteger(getExprTypeNode(srcExpr)));
                        emit(typeMap_.makeStore(typeNode, 1));
                    } else if ((*v->initializer)->kind == wvmcc::parser::Initializer::Kind::List) {
                        int baseAddr = allocRawLocal(WasmVM::ValueType::i64);
                        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)framePointerLocal_});
                        emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)info.frameOffset});
                        emit(WasmVM::Instr::I64_add{});
                        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)baseAddr});
                        // #223: zero the object first, so the subobjects the
                        // list leaves out are zero (6.7.9p21). A braced scalar
                        // (`int x = {5};`, address taken) has no such subobject.
                        if (isAggregateType)
                            emitZeroFill(baseAddr, 1, typeMap_.byteSize(typeNode));
                        emitListInitializer(baseAddr, typeNode, *v->initializer, 1);
                    }
                }
            } else {
                ScalarLocal info;
                info.type = typeNode;
                info.isAddressTaken = false;
                info.localIndex = slotOrOffset;
                symbolTable_.define(name, info);
                localNames_[(WasmVM::index_t)slotOrOffset] = name;   // #339

                // A braced scalar initializer `int b = {42}` (6.7.9p11) is a
                // single-element list; unwrap it to the inner expression so the
                // scalar store below applies.
                wvmcc::parser::ExprPtr initExpr;
                if (v->initializer) {
                    const auto& ini = **v->initializer;
                    if (ini.kind == wvmcc::parser::Initializer::Kind::Expr)
                        initExpr = ini.expr;
                    else if (ini.kind == wvmcc::parser::Initializer::Kind::List
                             && ini.clauses.size() == 1
                             && ini.clauses[0].designators.empty()
                             && ini.clauses[0].init
                             && ini.clauses[0].init->kind == wvmcc::parser::Initializer::Kind::Expr)
                        initExpr = ini.clauses[0].init->expr;
                }
                if (initExpr) {
                    emitExpr(initExpr);
                    // Convert initializer to local's declared type if needed.
                    auto rhsVt = getExprType(initExpr);
                    auto lhsVt = typeNode ? typeMap_.toWasmType(typeNode)
                                          : WasmVM::ValueType::i32;
                    // #233: a _Bool local gets 0/1 from the value itself.
                    emitScalarConversion(this, typeMap_, rhsVt, typeNode, lhsVt,
                                         typeMap_.isUnsignedScalarInteger(getExprTypeNode(initExpr)));
                    // #245: a char/short local is an i32 with no width of its
                    // own; reduce the value to the type's width, as assignment
                    // does (emitAssignmentConversion).
                    emitIntegerNarrow(typeNode);
                    emit(WasmVM::Instr::Local_set{(WasmVM::index_t)slotOrOffset});
                }
            }
        } else if constexpr (std::is_same_v<T, wvmcc::parser::StmtPtr>) {
            emitStmt(v);
        }
        // StaticAssert: ignored in codegen
    }, item->item);
}

void FunctionCodegen::emitReturnStmt(const wvmcc::parser::ReturnStmt& stmt) {
    if (hiddenRetPtrLocal_ != -1) {
        // Struct return: copy value to hidden sret pointer, no Wasm result.
        if (stmt.value) {
            emitStructCopyToHiddenPtr(*stmt.value);
        }
    } else if (stmt.value) {
        emitExpr(*stmt.value);
        // The return value is converted as if by assignment to the function's
        // return type (6.8.6.4): coerce its Wasm value type (incl. float<->int,
        // i32<->i64) and reduce to the target width, so e.g. `return 3.75;` in
        // an int function truncates and `return 260;` in an unsigned-char
        // function wraps — otherwise the validator rejects the type mismatch.
        if (returnWasmType_.has_value()) {
            auto srcVt = getExprType(*stmt.value);
            // #233: a _Bool result is 0/1 from the value itself.
            emitScalarConversion(this, typeMap_, srcVt, returnScalarType_, *returnWasmType_,
                                 typeMap_.isUnsignedScalarInteger(getExprTypeNode(*stmt.value)));
            emitIntegerNarrow(returnScalarType_);
        }
    }
    // #155: the epilogue is inserted here once the whole body is emitted —
    // the frame may still grow, and may not even exist yet.
    returnSites_.push_back(instrBuffer_.size());
    emit(WasmVM::Instr::Return{});
}

void FunctionCodegen::emitStructCopyToHiddenPtr(const wvmcc::parser::ExprPtr& srcExpr) {
    if (!returnTypeNode_ || !returnTypeNode_->su) {
        emitUnimplemented("internal error: struct return missing layout info",   // #324
                          srcExpr ? srcExpr->span : std::optional<wvmcc::SourceSpan>{});
        return;
    }

    // Get the source address (lvalue address on shadow stack).
    const CopySide src = emitCopySide(srcExpr);

    // Copy the source struct into the hidden sret buffer. The caller always
    // allocates that buffer in its own shadow stack and passes an untagged
    // mem[1] frame offset (see the call-site sret setup), so the destination
    // is mem[1]. (Storing to mem[0] wrote the struct to the wrong memory —
    // LANG-6.7.9-08.)
    //
    // The source is wherever the returned object lives: a local in mem[1], a
    // file-scope object in mem[0], or behind a pointer whose memory is only
    // known from its tag. This used to read mem[1] unconditionally, so
    // `return g;` with `g` at file scope handed back the stack's bytes at
    // g's offset — zeros, silently (#145). emitAggregateCopy dispatches on
    // the source's address kind the way struct assignment already does.
    //
    // Bytewise, not field-by-field: a field-by-field copy has to pick a
    // load/store width per member, which only exists for *scalar* members. An
    // array or nested-struct member has no scalar width, so it copied just its
    // leading chunk and dropped the rest. Copying the object's bytes is both
    // correct for every member type and simpler, and padding coming along is
    // harmless.
    CopySide dst{AddrKind::Mem1};
    dst.local = hiddenRetPtrLocal_;
    emitAggregateCopy(dst, src, typeMap_.byteSize(returnTypeNode_));
}

void FunctionCodegen::emitBytewiseCopy(int dstAddrLocal, uint8_t dstMemidx,
                                       int srcAddrLocal, uint8_t srcMemidx, size_t size) {
    using O = WasmVM::offset_t;
    auto copy = [&](WasmVM::WasmInstr ld, WasmVM::WasmInstr st) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)dstAddrLocal});
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)srcAddrLocal});
        emit(ld);   // load chunk from src (uses its own byte offset)
        emit(st);   // store chunk to dst (consumes [dstAddr, value])
    };
    size_t off = 0;
    while (size - off >= 8) {
        copy(WasmVM::Instr::I64_load{srcMemidx, (O)off, 3}, WasmVM::Instr::I64_store{dstMemidx, (O)off, 3});
        off += 8;
    }
    if (size - off >= 4) {
        copy(WasmVM::Instr::I32_load{srcMemidx, (O)off, 2}, WasmVM::Instr::I32_store{dstMemidx, (O)off, 2});
        off += 4;
    }
    if (size - off >= 2) {
        copy(WasmVM::Instr::I32_load16_u{srcMemidx, (O)off, 1}, WasmVM::Instr::I32_store16{dstMemidx, (O)off, 1});
        off += 2;
    }
    if (size - off >= 1) {
        copy(WasmVM::Instr::I32_load8_u{srcMemidx, (O)off, 0}, WasmVM::Instr::I32_store8{dstMemidx, (O)off, 0});
        off += 1;
    }
}

void FunctionCodegen::emitZeroFill(int addrLocal, uint8_t memidx, size_t size) {
    using O = WasmVM::offset_t;
    auto zero = [&](WasmVM::WasmInstr c, WasmVM::WasmInstr st) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)addrLocal});
        emit(c);
        emit(st);   // consumes [addr, 0]; the chunk's offset is in the store
    };
    size_t off = 0;
    while (size - off >= 8) {
        zero(WasmVM::Instr::I64_const{0}, WasmVM::Instr::I64_store{memidx, (O)off, 3});
        off += 8;
    }
    if (size - off >= 4) {
        zero(WasmVM::Instr::I32_const{0}, WasmVM::Instr::I32_store{memidx, (O)off, 2});
        off += 4;
    }
    if (size - off >= 2) {
        zero(WasmVM::Instr::I32_const{0}, WasmVM::Instr::I32_store16{memidx, (O)off, 1});
        off += 2;
    }
    if (size - off >= 1) {
        zero(WasmVM::Instr::I32_const{0}, WasmVM::Instr::I32_store8{memidx, (O)off, 0});
        off += 1;
    }
}

// #79: does an indirect call through `callee` (a function-pointer expression)
// leave a value on the stack? False for a `void` return (call_indirect pushes
// nothing, so the expression-statement path must not emit a Drop). Struct
// returns currently still leave the sret pointer.
bool FunctionCodegen::indirectCallLeavesValue(const wvmcc::parser::ExprPtr& callee) {
    auto ct = getExprTypeNode(callee);
    auto fn = ct;
    if (fn && fn->kind == wvmcc::parser::TypeNode::Kind::Pointer) fn = fn->pointee;
    if (!fn || fn->kind != wvmcc::parser::TypeNode::Kind::Function) return true;
    auto ret = fn->element;
    bool isVoidRet = !ret
        || (ret->kind == wvmcc::parser::TypeNode::Kind::Builtin
            && !ret->simple.empty()
            && ret->simple[0]
               == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void);
    return !isVoidRet;
}

// Whether evaluating `expr` for its value pushes exactly one result onto the
// stack (so a discarding context must Drop it). Almost everything does; the
// exceptions are void/struct-returning calls and the void va_* builtins.
bool FunctionCodegen::exprLeavesValue(const wvmcc::parser::ExprPtr& expr) {
    if (!expr) return false;
    // #174: a cast to void, a void ?: and a void comma push nothing.
    if (expr->kind != wvmcc::parser::Expr::Kind::Call) return !exprIsVoid(expr);
    const auto& call = static_cast<const wvmcc::parser::CallExpr&>(*expr);
    if (call.callee && call.callee->kind == wvmcc::parser::Expr::Kind::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*call.callee);
        if (id.name == "__builtin_va_start" || id.name == "__builtin_va_end"
            || id.name == "__builtin_va_copy" || id.name == "__builtin_wvmcc_longjmp")
            return false;
        if (id.name == "__builtin_va_arg") return true;
        auto funcSym = symbolTable_.lookupFunction(id.name);
        if (funcSym) {
            bool isVoidRet = !funcSym->type
                || (funcSym->type->kind == wvmcc::parser::TypeNode::Kind::Builtin
                    && !funcSym->type->simple.empty()
                    && funcSym->type->simple[0]
                       == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void);
            bool isStructRet = funcSym->type
                && (funcSym->type->kind == wvmcc::parser::TypeNode::Kind::Struct
                    || funcSym->type->kind == wvmcc::parser::TypeNode::Kind::Union);
            return !isVoidRet && !isStructRet;
        }
        // #79: not a direct call — the identifier names a function-pointer
        // variable. Decide from its pointee type.
        return indirectCallLeavesValue(call.callee);
    }
    // #79: indirect call through an arbitrary function-pointer expression.
    return indirectCallLeavesValue(call.callee);
}

// #174: does `expr` have void type? A cast to void (6.5.4p2), a call whose
// function returns void, a ?: whose second and third operands both have void
// type (6.5.15p3, p5), and a comma expression whose right operand is void
// (6.5.17p2). Such an expression pushes nothing.
bool FunctionCodegen::exprIsVoid(const wvmcc::parser::ExprPtr& expr) {
    using K = wvmcc::parser::Expr::Kind;
    if (!expr) return false;
    switch (expr->kind) {
    case K::Cast:
        return isVoidTypeNode(static_cast<const wvmcc::parser::CastExpr&>(*expr).type);
    case K::Ternary: {
        const auto& t = static_cast<const wvmcc::parser::TernaryExpr&>(*expr);
        return exprIsVoid(t.thenExpr) && exprIsVoid(t.elseExpr);
    }
    case K::Binary: {
        // A comma expression has its right operand's type (6.5.17p2).
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*expr);
        return b.op == "," && exprIsVoid(b.rhs);
    }
    case K::Call:
        // exprLeavesValue says false for a void call and for a struct return;
        // only the first is void.
        return !exprLeavesValue(expr) && !isStructOrUnionExpr(expr);
    default:
        return false;
    }
}

void FunctionCodegen::emitExprStmt(const wvmcc::parser::ExprStmt& stmt) {
    if (!stmt.expr) return;
    emitExpr(stmt.expr);
    if (exprLeavesValue(stmt.expr)) {
        emit(WasmVM::Instr::Drop{});
    }
}

wvmcc::parser::ExprPtr FunctionCodegen::selectGenericAssociation(
    const wvmcc::parser::GenericSelectionExpr& g) const {
    auto canon = [](wvmcc::parser::TypeNodePtr r) {
        // Lvalue conversion drops top-level cv-qualifiers (6.3.2.1p2).
        while (r && r->kind == wvmcc::parser::TypeNode::Kind::Qualified && r->pointee)
            r = r->pointee;
        return r;
    };
    auto ctrlType = canon(getExprTypeNode(g.controlling));
    // #263: a function designator converts to a pointer to its function type
    // (6.3.2.1p4), which getExprTypeNode gives without the parameter list;
    // `_Generic(f, int (*)(int): …)` compares that list (6.7.6.3p15), so take
    // it from the function's symbol. A function declared without a prototype
    // is not handled: its symbol does not record that.
    if (g.controlling && g.controlling->kind == wvmcc::parser::Expr::Kind::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*g.controlling);
        if (!symbolTable_.lookup(id.name).has_value()) {
            if (auto fs = symbolTable_.lookupFunction(id.name)) {
                auto fnTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                fnTn->kind = wvmcc::parser::TypeNode::Kind::Function;
                fnTn->element = fs->type;
                fnTn->hasParamTypeList = true;
                fnTn->isVariadic = fs->isVariadic;
                fnTn->params = fs->paramTypeNodes;
                auto ptr = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                ptr->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                ptr->pointee = fnTn;
                ctrlType = ptr;
            }
        }
    }
    for (const auto& assoc : g.assocs) {
        // #320: the association keeps its qualifiers; the controlling type
        // loses its top-level ones (Semantic::genericAssocMatches).
        if (!assoc.isDefault && assoc.type
            && wvmcc::parser::Semantic::genericAssocMatches(assoc.type, ctrlType))
            return assoc.expr;
    }
    for (const auto& assoc : g.assocs)
        if (assoc.isDefault) return assoc.expr;
    return nullptr;
}

namespace {
// True if `s` (or any nested statement) contains a `goto` whose target name is
// in `labels`. Used to detect non-local gotos into a block's labels.
bool stmtHasGotoTo(const wvmcc::parser::StmtPtr& s,
                   const std::unordered_map<std::string, int>& labels);
bool itemHasGotoTo(const wvmcc::parser::BlockItemPtr& bi,
                   const std::unordered_map<std::string, int>& labels) {
    if (!bi) return false;
    auto sp = std::get_if<wvmcc::parser::StmtPtr>(&bi->item);
    return sp && stmtHasGotoTo(*sp, labels);
}
bool stmtHasGotoTo(const wvmcc::parser::StmtPtr& s,
                   const std::unordered_map<std::string, int>& labels) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return false;
    switch (s->kind) {
    case K::Goto:
        return labels.count(static_cast<const wvmcc::parser::GotoStmt&>(*s).label) != 0;
    case K::Compound:
        for (const auto& it : static_cast<const wvmcc::parser::CompoundStmt&>(*s).items)
            if (itemHasGotoTo(it, labels)) return true;
        return false;
    case K::If: {
        const auto& i = static_cast<const wvmcc::parser::IfStmt&>(*s);
        return stmtHasGotoTo(i.thenStmt, labels)
            || (i.elseStmt && stmtHasGotoTo(*i.elseStmt, labels));
    }
    case K::While:   return stmtHasGotoTo(static_cast<const wvmcc::parser::WhileStmt&>(*s).body, labels);
    case K::DoWhile: return stmtHasGotoTo(static_cast<const wvmcc::parser::DoWhileStmt&>(*s).body, labels);
    case K::For: {
        const auto& f = static_cast<const wvmcc::parser::ForStmt&>(*s);
        for (const auto& bi : f.init)
            if (itemHasGotoTo(bi, labels)) return true;
        return stmtHasGotoTo(f.body, labels);
    }
    case K::Switch:  return stmtHasGotoTo(static_cast<const wvmcc::parser::SwitchStmt&>(*s).body, labels);
    case K::Case:    return stmtHasGotoTo(static_cast<const wvmcc::parser::CaseStmt&>(*s).stmt, labels);
    case K::Default: return stmtHasGotoTo(static_cast<const wvmcc::parser::DefaultStmt&>(*s).stmt, labels);
    case K::Label:   return stmtHasGotoTo(static_cast<const wvmcc::parser::LabelStmt&>(*s).stmt, labels);
    default:         return false;
    }
}

// Collect every label name in a statement subtree (labels have function scope,
// 6.2.1p3). Used for emitGotoStmt's fallback diagnostic.
void collectLabels(const wvmcc::parser::StmtPtr& s, std::unordered_set<std::string>& out);
void collectItemLabels(const wvmcc::parser::BlockItemPtr& bi, std::unordered_set<std::string>& out) {
    if (!bi) return;
    if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&bi->item)) collectLabels(*sp, out);
}
void collectLabels(const wvmcc::parser::StmtPtr& s, std::unordered_set<std::string>& out) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return;
    switch (s->kind) {
    case K::Label: {
        const auto& ls = static_cast<const wvmcc::parser::LabelStmt&>(*s);
        out.insert(ls.name);
        collectLabels(ls.stmt, out);
        return;
    }
    case K::Compound:
        for (const auto& it : static_cast<const wvmcc::parser::CompoundStmt&>(*s).items)
            collectItemLabels(it, out);
        return;
    case K::If: {
        const auto& i = static_cast<const wvmcc::parser::IfStmt&>(*s);
        collectLabels(i.thenStmt, out);
        if (i.elseStmt) collectLabels(*i.elseStmt, out);
        return;
    }
    case K::While:   collectLabels(static_cast<const wvmcc::parser::WhileStmt&>(*s).body, out); return;
    case K::DoWhile: collectLabels(static_cast<const wvmcc::parser::DoWhileStmt&>(*s).body, out); return;
    case K::For: {
        const auto& f = static_cast<const wvmcc::parser::ForStmt&>(*s);
        for (const auto& bi : f.init) collectItemLabels(bi, out);
        collectLabels(f.body, out);
        return;
    }
    case K::Switch:  collectLabels(static_cast<const wvmcc::parser::SwitchStmt&>(*s).body, out); return;
    case K::Case:    collectLabels(static_cast<const wvmcc::parser::CaseStmt&>(*s).stmt, out); return;
    case K::Default: collectLabels(static_cast<const wvmcc::parser::DefaultStmt&>(*s).stmt, out); return;
    default: return;
    }
}

// #167: collect the case/default labels nested inside a statement that belong
// to the switch being lowered — every Case/Default reached without crossing
// another switch (6.8.4.2p4: a case label belongs to the closest enclosing
// switch). Includes `s` itself when it is a case/default.
void collectNestedCases(const wvmcc::parser::StmtPtr& s,
                        std::vector<const wvmcc::parser::Stmt*>& out) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return;
    switch (s->kind) {
    case K::Case:
        out.push_back(s.get());
        collectNestedCases(static_cast<const wvmcc::parser::CaseStmt&>(*s).stmt, out);
        return;
    case K::Default:
        out.push_back(s.get());
        collectNestedCases(static_cast<const wvmcc::parser::DefaultStmt&>(*s).stmt, out);
        return;
    case K::Compound:
        for (const auto& it : static_cast<const wvmcc::parser::CompoundStmt&>(*s).items)
            if (it)
                if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&it->item))
                    collectNestedCases(*sp, out);
        return;
    case K::If: {
        const auto& i = static_cast<const wvmcc::parser::IfStmt&>(*s);
        collectNestedCases(i.thenStmt, out);
        if (i.elseStmt) collectNestedCases(*i.elseStmt, out);
        return;
    }
    case K::While:   collectNestedCases(static_cast<const wvmcc::parser::WhileStmt&>(*s).body, out); return;
    case K::DoWhile: collectNestedCases(static_cast<const wvmcc::parser::DoWhileStmt&>(*s).body, out); return;
    case K::For:     collectNestedCases(static_cast<const wvmcc::parser::ForStmt&>(*s).body, out); return;
    case K::Label:   collectNestedCases(static_cast<const wvmcc::parser::LabelStmt&>(*s).stmt, out); return;
    default:         return; // K::Switch: its labels are its own
    }
}

// Scan for the goto/label block relationship (analyzeGotoLabels). A label is
// "chain-visible" from a goto iff it is a direct item of some compound block
// that encloses the goto — exactly the labels the dispatch-loop chaining in
// emitGotoStmt can reach without entering a scope. Everything else a goto
// targets is an entry-target. Labels that are not direct block items (label
// chains `L1: L2:`, labels under case/if without braces, switch bodies) get
// parent block -1: never chain-visible.
struct GotoScan {
    std::unordered_map<std::string, int> labelParent;   // label -> block id or -1
    std::vector<std::pair<std::string, std::vector<int>>> gotos; // label, enclosing blocks
    std::vector<std::string> labelOrder;                // source order for id assignment
    int nextBlockId = 0;
};
void scanStmtForGotos(const wvmcc::parser::StmtPtr& s, GotoScan& gs,
                      std::vector<int>& blockStack, bool atItemLevel);
void scanItemsForGotos(const std::vector<wvmcc::parser::BlockItemPtr>& items, GotoScan& gs,
                       std::vector<int>& blockStack) {
    blockStack.push_back(gs.nextBlockId++);
    for (const auto& bi : items) {
        if (!bi) continue;
        if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&bi->item))
            scanStmtForGotos(*sp, gs, blockStack, /*atItemLevel=*/true);
    }
    blockStack.pop_back();
}
void scanStmtForGotos(const wvmcc::parser::StmtPtr& s, GotoScan& gs,
                      std::vector<int>& blockStack, bool atItemLevel) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return;
    switch (s->kind) {
    case K::Goto:
        gs.gotos.emplace_back(static_cast<const wvmcc::parser::GotoStmt&>(*s).label, blockStack);
        return;
    case K::Label: {
        const auto& ls = static_cast<const wvmcc::parser::LabelStmt&>(*s);
        gs.labelParent[ls.name] = atItemLevel ? blockStack.back() : -1;
        gs.labelOrder.push_back(ls.name);
        scanStmtForGotos(ls.stmt, gs, blockStack, /*atItemLevel=*/false);
        return;
    }
    case K::Compound:
        scanItemsForGotos(static_cast<const wvmcc::parser::CompoundStmt&>(*s).items, gs, blockStack);
        return;
    case K::If: {
        const auto& i = static_cast<const wvmcc::parser::IfStmt&>(*s);
        scanStmtForGotos(i.thenStmt, gs, blockStack, false);
        if (i.elseStmt) scanStmtForGotos(*i.elseStmt, gs, blockStack, false);
        return;
    }
    case K::While:   scanStmtForGotos(static_cast<const wvmcc::parser::WhileStmt&>(*s).body, gs, blockStack, false); return;
    case K::DoWhile: scanStmtForGotos(static_cast<const wvmcc::parser::DoWhileStmt&>(*s).body, gs, blockStack, false); return;
    case K::For:     scanStmtForGotos(static_cast<const wvmcc::parser::ForStmt&>(*s).body, gs, blockStack, false); return;
    case K::Switch:  scanStmtForGotos(static_cast<const wvmcc::parser::SwitchStmt&>(*s).body, gs, blockStack, false); return;
    case K::Case:    scanStmtForGotos(static_cast<const wvmcc::parser::CaseStmt&>(*s).stmt, gs, blockStack, false); return;
    case K::Default: scanStmtForGotos(static_cast<const wvmcc::parser::DefaultStmt&>(*s).stmt, gs, blockStack, false); return;
    default: return;
    }
}
} // namespace

void FunctionCodegen::analyzeGotoLabels(const std::vector<wvmcc::parser::BlockItemPtr>& body) {
    labelId_.clear();
    maxLabelId_ = 0;
    entryTargets_.clear();
    functionLabels_.clear();
    nestedCaseLabel_.clear();
    gotoTargetLocal_ = -1;

    GotoScan gs;
    std::vector<int> blockStack;
    scanItemsForGotos(body, gs, blockStack);

    for (const auto& name : gs.labelOrder) {
        functionLabels_.insert(name);
        idOf(name);                              // ids in source order
    }
    for (const auto& [label, enclosing] : gs.gotos) {
        auto it = gs.labelParent.find(label);
        if (it == gs.labelParent.end()) continue;       // undeclared: parser errored
        if (it->second < 0 ||
            std::find(enclosing.begin(), enclosing.end(), it->second) == enclosing.end()) {
            entryTargets_.insert(label);
        }
    }
}

int FunctionCodegen::idOf(const std::string& label) {
    int& id = labelId_[label];
    if (id == 0) id = ++maxLabelId_;
    return id;
}

int FunctionCodegen::ensureGotoTargetLocal() {
    if (gotoTargetLocal_ < 0) gotoTargetLocal_ = allocRawLocal(WasmVM::ValueType::i32);
    return gotoTargetLocal_;
}

std::vector<std::string> FunctionCodegen::entryTargetNamesIn(const wvmcc::parser::StmtPtr& s) {
    std::vector<std::string> out;
    if (entryTargets_.empty()) return out;
    std::unordered_set<std::string> labels;
    collectLabels(s, labels);
    for (const auto& name : labels)
        if (entryTargets_.count(name)) out.push_back(name);
    if (!nestedCaseLabel_.empty()) {          // #167: nested case/default labels
        std::vector<const wvmcc::parser::Stmt*> nodes;
        collectNestedCases(s, nodes);
        for (const auto* n : nodes) {
            auto it = nestedCaseLabel_.find(n);
            if (it != nestedCaseLabel_.end() && entryTargets_.count(it->second))
                out.push_back(it->second);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

void FunctionCodegen::emitPendingTargetInSet(const std::vector<std::string>& names) {
    int t = ensureGotoTargetLocal();
    bool first = true;
    for (const auto& name : names) {
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)t});
        emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)idOf(name)});
        emit(WasmVM::Instr::I32_eq{});
        if (!first) emit(WasmVM::Instr::I32_or{});
        first = false;
    }
}

bool FunctionCodegen::topLevelNeedsGotoDispatch(
        const std::vector<wvmcc::parser::BlockItemPtr>& items) {
    using K = wvmcc::parser::Stmt::Kind;
    std::unordered_map<std::string, int> labelIdx;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i]) continue;
        if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&items[i]->item))
            if (*sp && (*sp)->kind == K::Label)
                labelIdx[static_cast<const wvmcc::parser::LabelStmt&>(**sp).name] = (int)i;
    }
    // A block any of whose items contains an entry-target label may be entered
    // with a pending goto target that must route into that item — dispatch.
    if (!entryTargets_.empty()) {
        for (const auto& item : items) {
            if (!item) continue;
            if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&item->item))
                if (*sp && !entryTargetNamesIn(*sp).empty()) return true;
        }
    }
    if (labelIdx.empty()) return false;
    std::vector<std::pair<int, int>> fwdRanges; // (goto idx, target label idx)
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i]) continue;
        auto sp = std::get_if<wvmcc::parser::StmtPtr>(&items[i]->item);
        if (!sp || !*sp) continue;
        // A direct top-level goto is simple iff it jumps forward to a label at
        // this level; a backward (target index <= goto index) one needs dispatch.
        if ((*sp)->kind == K::Goto) {
            auto it = labelIdx.find(static_cast<const wvmcc::parser::GotoStmt&>(**sp).label);
            if (it != labelIdx.end()) {
                if (it->second <= (int)i) return true;
                fwdRanges.emplace_back((int)i, it->second);
            }
            continue;
        }
        // A goto nested anywhere below this level (inside if/for/…/a label's
        // statement) targeting a label here is non-local — needs dispatch.
        if (stmtHasGotoTo(*sp, labelIdx)) return true;
    }
    // The forward lift expresses each goto→label range as a wrapping Block, so
    // two ranges must nest properly (or coincide at the target). Improperly
    // overlapping ranges need the dispatch loop instead.
    for (size_t a = 0; a + 1 < fwdRanges.size(); ++a)
        for (size_t b = a + 1; b < fwdRanges.size(); ++b) {
            auto [s1, e1] = fwdRanges[a];
            auto [s2, e2] = fwdRanges[b];
            if (s2 < e1 && e1 < e2) return true; // s1 <= s2 by construction
        }
    return false;
}

void FunctionCodegen::emitGotoDispatch(const std::vector<wvmcc::parser::BlockItemPtr>& items) {
    using K = wvmcc::parser::Stmt::Kind;

    // Split items into segments at (a) each top-level label (the label both
    // names and begins its segment) and (b) each item whose subtree contains
    // an entry-target label (so a pending target can route into that item).
    // Segment 0 is the entry code before the first boundary.
    std::vector<std::vector<wvmcc::parser::BlockItemPtr>> segments;
    segments.emplace_back();
    std::unordered_map<std::string, int> labelSeg;      // top-level label -> segment
    std::unordered_map<int, int> idSeg;                 // label id -> segment (routing)
    std::unordered_set<std::string> subtreeEntry;       // entry-targets under any item
    for (const auto& item : items) {
        const wvmcc::parser::StmtPtr* sp = item
            ? std::get_if<wvmcc::parser::StmtPtr>(&item->item) : nullptr;
        std::vector<std::string> entryHere;
        if (sp && *sp) entryHere = entryTargetNamesIn(*sp);
        bool isLabel = sp && *sp && (*sp)->kind == K::Label;
        if (isLabel || !entryHere.empty()) {
            if (!segments.back().empty()) segments.emplace_back();
            int seg = (int)segments.size() - 1;
            if (isLabel) {
                const auto& name = static_cast<const wvmcc::parser::LabelStmt&>(**sp).name;
                labelSeg[name] = seg;
                idSeg[idOf(name)] = seg;
            }
            for (const auto& name : entryHere) {
                subtreeEntry.insert(name);
                idSeg.emplace(idOf(name), seg);   // a top-level label wins over its subtree
            }
        }
        segments.back().push_back(item);
    }
    int N = (int)segments.size();

    // The dispatch state is the function-wide pending-target local: 0 (its
    // initial value — Wasm locals are zero-initialized, and a consumed target
    // is reset to 0) means sequential entry at segment 0; a label id routes to
    // the segment owning (or containing) that label. Not initialized here: a
    // pending id set by a goto must survive into this dispatch (descent).
    int target = ensureGotoTargetLocal();

    emit(WasmVM::Instr::Block{std::nullopt});                           // $exit
    int exitDepth = currentBlockDepth_;
    emit(WasmVM::Instr::Loop{std::nullopt});                            // $dispatch
    int loopDepth = currentBlockDepth_;

    // #133: a function that calls setjmp catches the longjmp tag around its
    // whole body, so a longjmp from any depth of call lands here. The catch
    // sits inside the dispatch loop because handling one ends in a branch back
    // into that loop — the same branch a `goto` to the setjmp site would make.
    const bool catchesLongjmp = usesSetjmp() && gotoDispatchStack_.empty();
    if (catchesLongjmp) {
        // The catch label receives the tag's payload plus the exception, so the
        // block it targets yields (i64, i32, exnref).
        WasmVM::FuncType caught;
        caught.results.push_back(WasmVM::ValueType::i64);   // jmp_buf address
        caught.results.push_back(WasmVM::ValueType::i32);   // value
        caught.results.push_back(WasmVM::ValueType::exnref);
        emit(WasmVM::Instr::Block{moduleCg_->internFuncType(caught)});  // $caught

        WasmVM::Instr::Try_table tt;
        tt.type = std::nullopt;                             // yields nothing
        WasmVM::Instr::TryCatchEntry clause;
        clause.kind = WasmVM::Instr::TryCatchEntry::CatchRef;
        clause.tag_idx = moduleCg_->longjmpTagForCatch();
        // Catch labels resolve in the context enclosing the try_table, so 0 is
        // $caught, the block just opened.
        clause.label_idx = 0;
        tt.catches.push_back(clause);
        emit(tt);
    }

    // Push this dispatch context; an outer one (nested goto-dispatch is rare
    // but legal) stays on the stack so gotos can still reach its labels. Note
    // segment-body emission below may push/pop nested contexts, so the stack
    // entry must not be referenced across emitBlockItem — use the locals.
    gotoDispatchStack_.push_back({loopDepth, exitDepth, labelSeg, subtreeEntry});

    // One block per segment; segment N-1 outermost so segment 0 is innermost
    // (mirrors emitSwitchStmt). br to $seg_i lands just after its End, where
    // segment i's code is emitted. The depths below are measured from here
    // rather than from the loop, so anything wrapped in between (the #133
    // try_table) does not shift them.
    const int segBase = currentBlockDepth_;
    for (int i = N - 1; i >= 0; --i) emit(WasmVM::Instr::Block{std::nullopt});

    // Dispatch: br_table[label id] -> end of the owning segment's block.
    // Ids of labels this block does not route (resolved by inner dispatches,
    // or > table size) take the default; they can never actually be pending
    // here, so the default is just a structural sink.
    auto segBrIdx = [&](int seg) {
        int depthAtOpen = segBase + N - seg;
        return (WasmVM::index_t)(currentBlockDepth_ - depthAtOpen);
    };
    emit(WasmVM::Instr::Local_get{(WasmVM::index_t)target});
    WasmVM::Instr::Br_table bt;
    bt.indices.push_back(segBrIdx(0));                  // id 0: sequential entry
    for (int id = 1; id <= maxLabelId_; ++id) {
        auto it = idSeg.find(id);
        bt.indices.push_back(it != idSeg.end()
            ? segBrIdx(it->second)
            : (WasmVM::index_t)(currentBlockDepth_ - exitDepth));
    }
    bt.indices.push_back((WasmVM::index_t)(currentBlockDepth_ - exitDepth)); // default
    emit(bt);

    // Segment bodies in source order. Sequential flow falls through segment
    // boundaries physically (the pending target is 0 then); gotos re-enter
    // via `br $dispatch`, and falling off the last body exits the loop.
    for (int i = 0; i < N; ++i) {
        emit(WasmVM::Instr::End{});                 // close segment i's block
        for (const auto& it : segments[i]) emitBlockItem(it);
    }

    if (catchesLongjmp) {
        emit(WasmVM::Instr::End{});                                     // try_table
        // Running off the end of the body is a normal return, not a resume.
        emit(WasmVM::Instr::Br{(WasmVM::index_t)(currentBlockDepth_ - exitDepth)});
        emit(WasmVM::Instr::End{});                                     // $caught
        emitLongjmpHandler(loopDepth);
    }

    emit(WasmVM::Instr::End{});  // close loop $dispatch
    emit(WasmVM::Instr::End{});  // close block $exit

    gotoDispatchStack_.pop_back();
}

void FunctionCodegen::emitItemsWithGotoLift(const std::vector<wvmcc::parser::BlockItemPtr>& items) {
    using K = wvmcc::parser::Stmt::Kind;

    // A block reached by a backward/non-local goto is lowered to a dispatch loop
    // (the simple forward-lift below only expresses same-level forward jumps).
    //
    // #133 forces the same lowering on the outermost block of a function that
    // calls setjmp, whether or not it contains a goto: a resume is a branch to
    // the setjmp site's label, and the dispatch loop is what it branches into.
    if (topLevelNeedsGotoDispatch(items) ||
        (usesSetjmp() && gotoDispatchStack_.empty())) {
        emitGotoDispatch(items);
        return;
    }

    // Pre-pass: collect labels at this level (label name → item index).
    std::unordered_map<std::string, size_t> labelIdx;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (!item) continue;
        if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&item->item)) {
            if (*sp && (*sp)->kind == K::Label) {
                const auto& ls = static_cast<const wvmcc::parser::LabelStmt&>(**sp);
                labelIdx[ls.name] = i;
            }
        }
    }

    // Stack of currently-open forward-goto wrapper Blocks. Each entry records
    // the item index at which the wrapping Block must close.
    struct OpenBlock { size_t closeAt; };
    std::vector<OpenBlock> openBlocks;

    for (size_t i = 0; i < items.size(); ++i) {
        while (!openBlocks.empty() && openBlocks.back().closeAt == i) {
            emit(WasmVM::Instr::End{});
            openBlocks.pop_back();
        }

        const auto& item = items[i];
        if (!item) continue;

        if (auto sp = std::get_if<wvmcc::parser::StmtPtr>(&item->item)) {
            if (*sp && (*sp)->kind == K::Goto) {
                const auto& gs = static_cast<const wvmcc::parser::GotoStmt&>(**sp);
                auto it = labelIdx.find(gs.label);
                if (it != labelIdx.end() && it->second > i) {
                    // Ranges nest properly here: topLevelNeedsGotoDispatch
                    // routed any improperly overlapping set to the dispatch
                    // loop before this lift ran.
                    emit(WasmVM::Instr::Block{std::nullopt});
                    openBlocks.push_back({it->second});
                    emit(WasmVM::Instr::Br{0});
                    continue;
                }
            }
        }

        emitBlockItem(item);
    }

    while (!openBlocks.empty()) {
        emit(WasmVM::Instr::End{});
        openBlocks.pop_back();
    }
}

void FunctionCodegen::emitCompoundStmt(const wvmcc::parser::CompoundStmt& stmt) {
    symbolTable_.pushScope();
    const size_t vlaMark = vlaLive_.size();
    emitItemsWithGotoLift(stmt.items);
    // #294: falling off the end leaves the block, releasing its VLAs.
    emitVlaRestoreTo(vlaMark);
    vlaLive_.resize(std::min(vlaLive_.size(), vlaMark));
    symbolTable_.popScope();
}

// Emit a controlling expression (6.8.4.1/6.8.5: compared unequal to 0) and
// leave an i32 on the stack that is nonzero iff the condition holds. Wasm's
// `if`/`br_if` consume an i32, so a wide (i64/pointer) or floating condition
// must be reduced here — emitting the raw value would leave the wrong type on
// the operand stack and fail module validation. Used by `if` and every loop.
void FunctionCodegen::emitConditionI32(const wvmcc::parser::ExprPtr& cond) {
    emitExpr(cond);
    switch (getExprType(cond).kind) {
        case WasmVM::ValueType::i64:
            // (m != 0) as a 0/1 i32, via two eqz's.
            emit(WasmVM::Instr::I64_eqz{});
            emit(WasmVM::Instr::I32_eqz{});
            break;
        case WasmVM::ValueType::f32:
            emit(WasmVM::Instr::F32_const{0.0f});
            emit(WasmVM::Instr::F32_ne{});
            break;
        case WasmVM::ValueType::f64:
            emit(WasmVM::Instr::F64_const{0.0});
            emit(WasmVM::Instr::F64_ne{});
            break;
        default:
            break; // i32 is already a valid condition operand
    }
}

void FunctionCodegen::emitIfStmt(const wvmcc::parser::IfStmt& stmt) {
    // 6.8.6.1 descent: when a pending goto target lies inside a branch, force
    // that branch without evaluating the controlling expression (jumping into
    // a scope must not run the condition or its side effects); the branch's
    // own dispatch/guards carry the target the rest of the way.
    auto thenEntries = entryTargetNamesIn(stmt.thenStmt);
    std::vector<std::string> elseEntries;
    if (stmt.elseStmt) elseEntries = entryTargetNamesIn(*stmt.elseStmt);

    if (thenEntries.empty() && elseEntries.empty()) {
        emitConditionI32(stmt.cond);
    } else {
        int c = allocRawLocal(WasmVM::ValueType::i32);
        emit(WasmVM::Instr::Block{std::nullopt});   // $condDone
        int doneDepth = currentBlockDepth_;
        if (!thenEntries.empty()) {
            emitPendingTargetInSet(thenEntries);
            emit(WasmVM::Instr::If{std::nullopt});
            emit(WasmVM::Instr::I32_const{1});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)c});
            emit(WasmVM::Instr::Br{(WasmVM::index_t)(currentBlockDepth_ - doneDepth)});
            emit(WasmVM::Instr::End{});
        }
        if (!elseEntries.empty()) {
            emitPendingTargetInSet(elseEntries);
            emit(WasmVM::Instr::If{std::nullopt});
            emit(WasmVM::Instr::I32_const{0});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)c});
            emit(WasmVM::Instr::Br{(WasmVM::index_t)(currentBlockDepth_ - doneDepth)});
            emit(WasmVM::Instr::End{});
        }
        emitConditionI32(stmt.cond);
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)c});
        emit(WasmVM::Instr::End{});                 // $condDone
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)c});
    }
    emit(WasmVM::Instr::If{std::nullopt});
    emitStmt(stmt.thenStmt);
    if (stmt.elseStmt) {
        emit(WasmVM::Instr::Else{});
        emitStmt(*stmt.elseStmt);
    }
    emit(WasmVM::Instr::End{});
}

void FunctionCodegen::emitWhileStmt(const wvmcc::parser::WhileStmt& stmt) {
    // block $break
    //   loop $top   (= $continue: re-evaluates the condition)
    //     <cond>; i32.eqz; br_if $break
    //     <body>
    //     br $top
    //   end
    // end
    emit(WasmVM::Instr::Block{std::nullopt});
    int breakD = currentBlockDepth_;
    emit(WasmVM::Instr::Loop{std::nullopt});
    int contD = currentBlockDepth_;
    pushLoop(breakD, contD);
    // 6.8.6.1 descent: a pending goto target inside the body enters it without
    // testing (or side-effecting) the condition; later iterations, with the
    // target consumed, test normally.
    bool hasEntry = !entryTargetNamesIn(stmt.body).empty();
    if (hasEntry) {
        emit(WasmVM::Instr::Block{std::nullopt});   // $skipCond
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)ensureGotoTargetLocal()});
        emit(WasmVM::Instr::Br_if{0});
    }
    emitConditionI32(stmt.cond);
    emit(WasmVM::Instr::I32_eqz{});
    emit(WasmVM::Instr::Br_if{breakDepth()});
    if (hasEntry) emit(WasmVM::Instr::End{});       // $skipCond
    emitStmt(stmt.body);
    emit(WasmVM::Instr::Br{continueDepth()});
    popControlFlow();
    emit(WasmVM::Instr::End{});
    emit(WasmVM::Instr::End{});
}

void FunctionCodegen::emitForStmt(const wvmcc::parser::ForStmt& stmt) {
    // block $break
    //   loop $loop
    //     <cond>; i32.eqz; br_if $break
    //     block $continue
    //       <body>            ; `continue` => br $continue
    //     end                 ; falls through to the step
    //     <step>
    //     br $loop            ; repeat (re-evaluate <cond>)
    //   end
    // end
    // C requires `continue` to run the loop's step before re-testing the
    // condition. The dedicated $continue block makes `continue` land *before*
    // the step (an earlier version branched to the loop top and skipped the
    // step, hanging any counting loop that used `continue`).
    symbolTable_.pushScope();
    const size_t vlaMark = vlaLive_.size();   // #294: VLAs of clause-1 come after
    // 6.8.6.1 descent: a pending goto target inside the body enters it without
    // running the init clause or testing the condition (their side effects
    // must not happen when jumping into the loop's scope); the step and later
    // iterations behave normally once the target is consumed.
    bool hasEntry = !entryTargetNamesIn(stmt.body).empty();
    // #199: a longjmp to a setjmp in the condition resumes at the condition
    // (7.13.2.1p4), so it must not run clause-1 again.
    const bool resumeAtCond = stmt.cond &&
        wvmcc::parser::setjmpsites::controlIsSetjmpSite(setjmpSites_, *stmt.cond);
    if (!stmt.init.empty()) {
        if (hasEntry || resumeAtCond) {
            emit(WasmVM::Instr::Block{std::nullopt});   // $skipInit
        }
        if (hasEntry) {
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)ensureGotoTargetLocal()});
            emit(WasmVM::Instr::Br_if{0});
        }
        if (resumeAtCond) {
            emitResumingHere();
            emit(WasmVM::Instr::Br_if{0});
        }
        for (const auto& bi : stmt.init) emitBlockItem(bi);
        if (hasEntry || resumeAtCond) emit(WasmVM::Instr::End{}); // $skipInit
    }
    emit(WasmVM::Instr::Block{std::nullopt});
    int breakD = currentBlockDepth_;
    emit(WasmVM::Instr::Loop{std::nullopt});
    int loopD = currentBlockDepth_;
    if (stmt.cond) {
        if (hasEntry) {
            emit(WasmVM::Instr::Block{std::nullopt});   // $skipCond
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)ensureGotoTargetLocal()});
            emit(WasmVM::Instr::Br_if{0});
        }
        emitConditionI32(*stmt.cond);
        emit(WasmVM::Instr::I32_eqz{});
        emit(WasmVM::Instr::Br_if{(WasmVM::index_t)(currentBlockDepth_ - breakD)});
        if (hasEntry) emit(WasmVM::Instr::End{});       // $skipCond
    }
    emit(WasmVM::Instr::Block{std::nullopt});
    int contD = currentBlockDepth_;
    pushLoop(breakD, contD);
    controlFlowStack_.top().breakVla = vlaMark;   // `break` leaves clause-1's scope too
    emitStmt(stmt.body);
    popControlFlow();
    emit(WasmVM::Instr::End{}); // end $continue — `continue` lands here
    if (stmt.step) {
        emitExpr(*stmt.step);
        // #189: a void step (`inc()`, `(void)x`) pushes nothing to drop.
        if (exprLeavesValue(*stmt.step)) emit(WasmVM::Instr::Drop{});
    }
    emit(WasmVM::Instr::Br{(WasmVM::index_t)(currentBlockDepth_ - loopD)});
    emit(WasmVM::Instr::End{}); // end $loop
    emit(WasmVM::Instr::End{}); // end $break
    // #294: leaving the for statement releases clause-1's VLAs.
    emitVlaRestoreTo(vlaMark);
    vlaLive_.resize(std::min(vlaLive_.size(), vlaMark));
    symbolTable_.popScope();
}

void FunctionCodegen::emitDoWhileStmt(const wvmcc::parser::DoWhileStmt& stmt) {
    // block $break
    //   loop $loop
    //     block $continue
    //       <body>            ; `continue` => br $continue
    //     end                 ; falls through to the condition
    //     <cond>; br_if $loop (loop back if true)
    //   end
    // end
    // #201: in a do statement `continue` jumps to the end of the loop body, so
    // the controlling expression is evaluated next (6.8.6.2p2). The dedicated
    // $continue block gives it that target, as in emitForStmt.
    emit(WasmVM::Instr::Block{std::nullopt});
    int breakD = currentBlockDepth_;
    emit(WasmVM::Instr::Loop{std::nullopt});
    int loopD = currentBlockDepth_;
    // #199: a longjmp to a setjmp in the condition resumes at the condition
    // (7.13.2.1p4), so it skips the body.
    const bool resumeAtCond =
        wvmcc::parser::setjmpsites::controlIsSetjmpSite(setjmpSites_, stmt.cond);
    if (resumeAtCond) {
        emit(WasmVM::Instr::Block{std::nullopt});   // $skipBody
        emitResumingHere();
        emit(WasmVM::Instr::Br_if{0});
    }
    emit(WasmVM::Instr::Block{std::nullopt});       // $continue
    int contD = currentBlockDepth_;
    pushLoop(breakD, contD);
    emitStmt(stmt.body);
    emit(WasmVM::Instr::End{});                     // $continue
    if (resumeAtCond) emit(WasmVM::Instr::End{});   // $skipBody
    emitConditionI32(stmt.cond);
    emit(WasmVM::Instr::Br_if{(WasmVM::index_t)(currentBlockDepth_ - loopD)});
    popControlFlow();
    emit(WasmVM::Instr::End{});
    emit(WasmVM::Instr::End{});
}

void FunctionCodegen::emitBreakStmt(const wvmcc::parser::BreakStmt& stmt) {
    if (controlFlowStack_.empty()) {
        emit(WasmVM::Instr::Unreachable{});
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: 'break' not inside loop or switch";   // #324: Parser
        d.span = stmt.span;
        diagnostics_.push_back(std::move(d));
        return;
    }
    emitVlaRestoreTo(controlFlowStack_.top().breakVla);   // #294
    emit(WasmVM::Instr::Br{breakDepth()});
}

void FunctionCodegen::emitContinueStmt(const wvmcc::parser::ContinueStmt& stmt) {
    // Continue requires an enclosing loop (skipping switches).
    auto stk = controlFlowStack_;
    bool hasLoop = false;
    size_t continueVla = 0;
    while (!stk.empty()) {
        if (stk.top().kind == ControlFlowEntry::Loop) { hasLoop = true; continueVla = stk.top().continueVla; break; }
        stk.pop();
    }
    if (!hasLoop) {
        emit(WasmVM::Instr::Unreachable{});
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "internal error: 'continue' not inside a loop";   // #324: Parser
        d.span = stmt.span;
        diagnostics_.push_back(std::move(d));
        return;
    }
    emitVlaRestoreTo(continueVla);   // #294
    emit(WasmVM::Instr::Br{continueDepth()});
}

void FunctionCodegen::emitLabelStmt(const wvmcc::parser::LabelStmt& stmt) {
    // Consume a pending goto target arriving at this label: dispatch loops and
    // the descent guards route on gotoTargetLocal_, and the matching label
    // resets it to 0 (sequential flow). Sequential arrival has it 0 already; a
    // pending id for a *deeper* label (descent through a label chain) must be
    // preserved, hence the equality test. Skipped entirely when no dispatch is
    // active and the label needs no inward routing (e.g. pure forward lifts).
    if (!gotoDispatchStack_.empty() || entryTargets_.count(stmt.name)) {
        int t = ensureGotoTargetLocal();
        emit(WasmVM::Instr::Local_get{(WasmVM::index_t)t});
        emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)idOf(stmt.name)});
        emit(WasmVM::Instr::I32_eq{});
        emit(WasmVM::Instr::If{std::nullopt});
        emit(WasmVM::Instr::I32_const{0});
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)t});
        emit(WasmVM::Instr::End{});
    }
    emitStmt(stmt.stmt);
}

void FunctionCodegen::emitGotoStmt(const wvmcc::parser::GotoStmt& stmt) {
    // Set the pending target to the label's id and branch back to the
    // innermost enclosing dispatch loop whose block subtree owns the label.
    // Its br_table then routes to the label's segment (chaining) or to the
    // item containing it (descent into a nested scope) — so forward, backward,
    // non-local, and into-nested-block jumps all lower the same way.
    for (auto ctx = gotoDispatchStack_.rbegin(); ctx != gotoDispatchStack_.rend(); ++ctx) {
        if (ctx->labelSeg.count(stmt.label) || ctx->subtreeEntry.count(stmt.label)) {
            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)idOf(stmt.label)});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)ensureGotoTargetLocal()});
            // #294: release the VLAs whose scope the jump leaves: those live
            // here but not at the label (6.2.4p7 and footnote 35).
            if (!vlaLive_.empty()) {
                size_t keep = 0;
                if (auto it = vlaAtLabel_.find(stmt.label); it != vlaAtLabel_.end())
                    while (keep < vlaLive_.size() && keep < it->second.size()
                           && vlaLive_[keep].decl == it->second[keep])
                        ++keep;
                emitVlaRestoreTo(keep);
            }
            emit(WasmVM::Instr::Br{(WasmVM::index_t)(currentBlockDepth_ - ctx->loopDepth)});
            return;
        }
    }
    // Forward same-level gotos are lifted in emitItemsWithGotoLift and emitted
    // there as Br; everything else resolves against a dispatch context above
    // (analyzeGotoLabels forces every routing block to dispatch). Reaching
    // here means the label does not exist (already rejected at parse time).
    emit(WasmVM::Instr::Unreachable{});
    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = functionLabels_.count(stmt.label)
        ? "internal error: goto lowering failed for label '" + stmt.label + "'"
        : "internal error: use of undeclared label '" + stmt.label + "'";   // #324: Parser
    d.span = stmt.span;
    diagnostics_.push_back(std::move(d));
}

namespace {
struct CaseEntry {
    long long value;
    int segmentIdx;     // index into segments[]
};
struct Segment {
    bool isDefault = false;
    std::vector<long long> caseValues;
    std::vector<wvmcc::parser::BlockItemPtr> body;  // statements and declarations (#276)
};
// #167: a case/default label nested inside a statement of the switch body.
// `segmentIdx` is the segment whose body holds that enclosing statement.
struct NestedCaseEntry {
    const wvmcc::parser::Stmt* node;
    bool isDefault;
    long long value;    // unused for default
    int segmentIdx;
};

// Walk a switch body and partition it into segments.
// One segment per case/default label (chained labels each get their own
// segment with empty body, falling through to the next).
// A statement holding nested case/default labels (#167) starts a segment of
// its own, so the dispatch can branch to it; its labels are returned in
// `nested`. Other statements before the first case label are dropped
// (unreachable), unless one of them holds a label a goto enters (#278,
// `holdsEntry`): then they all become a leading segment with no case values,
// which only that goto reaches and which falls through into the first case.
// A declaration of the body (#276) stays in place among the statements; one
// before the first label whose statements are dropped goes to
// `preLabelDecls` instead, so its name is still declared for the rest of the
// body (6.2.1p4) while its initializer is never executed (6.8.4.2p7 example).
static void collectSwitchSegments(const wvmcc::parser::StmtPtr& body,
                                  std::vector<Segment>& segments,
                                  int& defaultSegIdx,
                                  std::vector<CaseEntry>& cases,
                                  std::vector<NestedCaseEntry>& nested,
                                  std::vector<wvmcc::Diagnostic>& diags,
                                  const std::function<long long(long long)>& convert,
                                  const std::function<bool(const wvmcc::parser::StmtPtr&)>& holdsEntry,
                                  std::vector<wvmcc::parser::BlockItemPtr>& preLabelDecls) {
    using namespace wvmcc::parser;
    if (!body) return;

    auto asItem = [](const StmtPtr& s) {
        auto bi = std::make_shared<BlockItem>();
        bi->item = s;
        return BlockItemPtr(bi);
    };

    // #278: statements before the first label, kept as segment 0 only when a
    // goto enters one of them. #276: their declarations are kept either way.
    std::vector<BlockItemPtr> preLabel;
    auto flushPreLabel = [&]() {
        if (!segments.empty() || preLabel.empty()) return;
        bool entered = false;
        for (const auto& p : preLabel) {
            auto sp = std::get_if<StmtPtr>(&p->item);
            if (sp && holdsEntry(*sp)) { entered = true; break; }
        }
        if (entered) {
            segments.emplace_back();
            segments.back().body = preLabel;
        } else {
            for (const auto& p : preLabel)
                if (std::holds_alternative<DeclarationPtr>(p->item)) preLabelDecls.push_back(p);
        }
        preLabel.clear();
    };

    // 6.8.4.2p3 checks span direct and nested labels alike.
    auto isDupValue = [&](long long v) {
        for (const auto& c : cases) if (c.value == v) return true;
        for (const auto& n : nested) if (!n.isDefault && n.value == v) return true;
        return false;
    };
    auto hasDefault = [&]() {
        if (defaultSegIdx != -1) return true;
        for (const auto& n : nested) if (n.isDefault) return true;
        return false;
    };

    std::function<void(const StmtPtr&)> process = [&](const StmtPtr& s) {
        if (!s) return;
        if (s->kind == Stmt::Kind::Case) {
            const auto& cs = static_cast<const CaseStmt&>(*s);
            flushPreLabel();
            segments.emplace_back();
            auto v = ConstExprEvaluator::evalIntegerConstantExpr(cs.value);
            if (v.has_value()) v = convert(*v);  // 6.8.4.2p5, before the p3 check (#178)
            // #317: Semantic::checkSwitchLabels rejects a case label that is
            // not an integer constant expression, so `v` has a value here.
            if (v.has_value()) {
                // 6.8.4.2p3: no two case constant expressions in the same
                // switch may have the same value. Nested switches keep their
                // own sets — this walk never descends into one (a SwitchStmt
                // lands in a segment body untouched). #317: Semantic reports
                // this when it knows the controlling type for certain.
                if (isDupValue(*v)) {
                    wvmcc::Diagnostic d;
                    d.severity = wvmcc::Diagnostic::Severity::Error;
                    d.message = "internal error: duplicate case value " + std::to_string(*v) + " in switch";
                    d.span = cs.span;
                    diags.push_back(std::move(d));
                } else {
                    segments.back().caseValues.push_back(*v);
                    cases.push_back({*v, (int)segments.size() - 1});
                }
            }
            process(cs.stmt);
        } else if (s->kind == Stmt::Kind::Default) {
            const auto& ds = static_cast<const DefaultStmt&>(*s);
            flushPreLabel();
            segments.emplace_back();
            segments.back().isDefault = true;
            // 6.8.4.2p3: at most one default label in a switch (#317:
            // Semantic::checkSwitchLabels rejects a second one).
            if (!hasDefault()) defaultSegIdx = (int)segments.size() - 1;
            process(ds.stmt);
        } else {
            std::vector<const Stmt*> inner;
            collectNestedCases(s, inner);
            if (inner.empty()) {
                if (segments.empty()) {  // pre-label stmt (#278: see flushPreLabel)
                    preLabel.push_back(asItem(s));
                    return;
                }
                segments.back().body.push_back(asItem(s));
                return;
            }
            flushPreLabel();
            if (segments.empty() || !segments.back().body.empty()) segments.emplace_back();
            const int seg = (int)segments.size() - 1;
            for (const Stmt* n : inner) {
                if (n->kind == Stmt::Kind::Case) {
                    const auto& cs = static_cast<const CaseStmt&>(*n);
                    auto v = ConstExprEvaluator::evalIntegerConstantExpr(cs.value);
                    if (v.has_value()) v = convert(*v);  // 6.8.4.2p5 (#178)
                    // #317: Semantic::checkSwitchLabels rejects a case label
                    // that is not an integer constant expression, so `v` has a
                    // value here.
                    if (!v.has_value()) continue;
                    if (isDupValue(*v)) {
                        wvmcc::Diagnostic d;
                        d.severity = wvmcc::Diagnostic::Severity::Error;
                        d.message = "internal error: duplicate case value " + std::to_string(*v) + " in switch";
                        d.span = cs.span;
                        diags.push_back(std::move(d));
                    } else {
                        nested.push_back({n, false, *v, seg});
                    }
                } else if (!hasDefault()) {   // #317: Semantic rejects a second default
                    nested.push_back({n, true, 0, seg});
                }
            }
            segments.back().body.push_back(asItem(s));
        }
    };

    if (body->kind == Stmt::Kind::Compound) {
        const auto& cs = static_cast<const CompoundStmt&>(*body);
        for (const auto& item : cs.items) {
            if (!item) continue;
            if (auto stmtPtr = std::get_if<StmtPtr>(&item->item)) {
                if (*stmtPtr) process(*stmtPtr);
            } else if (std::holds_alternative<DeclarationPtr>(item->item)) {
                // #276: a declaration is in scope for the rest of the body
                // (6.2.1p4) and initialized when execution reaches it.
                if (segments.empty()) preLabel.push_back(item);
                else segments.back().body.push_back(item);
            }
        }
    } else {
        process(body);
    }
    flushPreLabel();
}
} // namespace

void FunctionCodegen::emitSwitchStmt(const wvmcc::parser::SwitchStmt& stmt) {
    using namespace wvmcc::parser;

    // #275: 6.8.6.1 descent into a switch body. A pending goto target whose
    // label is in the body enters the segment holding it without evaluating
    // the controlling expression, and the segment's statements are routed by
    // the compound dispatch (emitGotoDispatch). Only labels a goto actually
    // enters (user labels, taken before the #167 nested-case names are
    // registered below) do this, so a switch without them emits as before.
    const auto entries = entryTargetNamesIn(stmt.body);
    const std::unordered_set<std::string> userEntries(entries.begin(), entries.end());

    std::vector<Segment> segments;
    int defaultSegIdx = -1;
    std::vector<CaseEntry> cases;
    std::vector<NestedCaseEntry> nested;
    // 6.8.4.2p5: each case constant is converted to the promoted type of the
    // controlling expression, and p3 forbids duplicates *after* that
    // conversion (#178). A 64-bit controlling type keeps the value as is; an
    // `unsigned int` one keeps its low 32 bits zero-extended; anything else
    // promotes to `int` and keeps its low 32 bits sign-extended.
    const auto condType = getExprTypeNode(stmt.cond);
    const bool condWide = getExprType(stmt.cond) == WasmVM::ValueType::i64;
    const bool condUnsigned32 = !condWide && typeMap_.isUnsignedScalarInteger(condType)
                                && typeMap_.byteSize(condType) == 4;
    auto convertCase = [&](long long v) -> long long {
        if (condWide) return v;
        if (condUnsigned32) return (long long)(uint32_t)(uint64_t)v;
        return (long long)(int32_t)(uint32_t)(uint64_t)v;
    };
    auto holdsEntry = [&](const StmtPtr& s) {
        if (userEntries.empty()) return false;
        for (const auto& name : entryTargetNamesIn(s))
            if (userEntries.count(name)) return true;
        return false;
    };
    std::vector<BlockItemPtr> preLabelDecls;
    collectSwitchSegments(stmt.body, segments, defaultSegIdx, cases, nested, diagnostics_,
                          convertCase, holdsEntry, preLabelDecls);

    // #275: the user entry targets in each segment. Since #278 a label before
    // the first case label is in the leading segment, so every entry label is
    // placed; the check below only guards that.
    std::vector<std::vector<std::string>> segEntries(segments.size());
    if (!userEntries.empty()) {
        std::unordered_set<std::string> placed;
        for (size_t i = 0; i < segments.size(); ++i) {
            std::unordered_set<std::string> here;
            for (const auto& item : segments[i].body) {
                auto sp = std::get_if<StmtPtr>(&item->item);
                if (!sp) continue;
                for (const auto& name : entryTargetNamesIn(*sp))
                    if (userEntries.count(name)) here.insert(name);
            }
            segEntries[i].assign(here.begin(), here.end());
            std::sort(segEntries[i].begin(), segEntries[i].end());
            placed.insert(here.begin(), here.end());
        }
        for (const auto& name : entries) {
            if (!placed.count(name)) {
                emitUnimplemented(
                    "internal error: goto into a switch body could not be routed to its label (label '"   // #324
                        + name + "')",
                    stmt.span);
                return;
            }
        }
    }

    // #167: give each nested case/default label a synthetic entry-target name
    // (registered after the goto check above, which looks for user labels
    // only) so the descent guards of the enclosing statements route to it.
    std::vector<int> nestedId(nested.size(), 0);
    for (size_t i = 0; i < nested.size(); ++i) {
        std::string name = "case#" + std::to_string(++nestedCaseCount_);
        nestedCaseLabel_[nested[i].node] = name;
        entryTargets_.insert(name);
        nestedId[i] = idOf(name);
    }

    // #276: the body's declarations are scoped to it (6.2.1p4).
    const bool bodyScope = stmt.body && stmt.body->kind == Stmt::Kind::Compound;
    if (bodyScope) symbolTable_.pushScope();

    // Open the outer break-target Block.
    emit(WasmVM::Instr::Block{std::nullopt});
    pushSwitch();
    int breakD = currentBlockDepth_;  // depth after break-block open

    int N = (int)segments.size();
    if (N == 0) {
        // No cases at all: just evaluate the switch expression for side effects.
        emitExpr(stmt.cond);
        emit(WasmVM::Instr::Drop{});
        popControlFlow();
        emit(WasmVM::Instr::End{});
        if (bodyScope) symbolTable_.popScope();
        return;
    }

    // Open one Block per segment, outermost (segment N-1) first so segment 0
    // is innermost and falls through to segment 1, ..., N-1 in source order.
    // Depth assigned to segment i is (breakD + N - i).
    for (int i = N - 1; i >= 0; --i) {
        emit(WasmVM::Instr::Block{std::nullopt});
    }

    // Emit dispatch inside the innermost block.
    // Decide dense vs. sparse using the case-value range vs. count. A nested
    // label needs the pending target set before its branch, which a br_table
    // slot cannot do, so a switch with nested labels always uses the chain.
    bool dense = !cases.empty() && nested.empty();
    long long minV = 0, maxV = 0;
    if (!cases.empty()) {
        minV = cases[0].value;
        maxV = cases[0].value;
        for (const auto& c : cases) {
            if (c.value < minV) minV = c.value;
            if (c.value > maxV) maxV = c.value;
        }
        long long range = maxV - minV;
        long long count = (long long)cases.size();
        // dense if range <= 4 * count and the range fits in a reasonable table
        if (range < 0 || range > (long long)(4 * count) || range > 1024) dense = false;
    }

    int defaultBrIdx;  // Br depth from the innermost block to the default target
    {
        int defaultDepthAtOpen;
        if (defaultSegIdx >= 0) {
            defaultDepthAtOpen = breakD + N - defaultSegIdx;
        } else {
            defaultDepthAtOpen = breakD;  // jump to end of break block
        }
        defaultBrIdx = currentBlockDepth_ - defaultDepthAtOpen;
    }

    auto segBrIdx = [&](int segIdx) {
        int depthAtOpen = breakD + N - segIdx;
        return currentBlockDepth_ - depthAtOpen;
    };

    // 6.8.4.2p5: the comparison is done in the promoted type of the
    // controlling expression. A 64-bit controlling value (long, long long and
    // their unsigned forms) is compared in i64, so a case constant above 2^32
    // never matches a value that only shares its low 32 bits (#166).
    const bool wide = getExprType(stmt.cond) == WasmVM::ValueType::i64;

    // #275: a pending goto target in the body branches straight to its
    // segment; the controlling expression is not evaluated (6.8.6.1p2).
    for (int i = 0; i < N; ++i) {
        if (segEntries[i].empty()) continue;
        emitPendingTargetInSet(segEntries[i]);
        emit(WasmVM::Instr::If{std::nullopt});
        emit(WasmVM::Instr::Br{(WasmVM::index_t)segBrIdx(i)});
        emit(WasmVM::Instr::End{});
    }

    if (dense) {
        // <expr>; if min != 0: const min; sub; br_table table default
        emitExpr(stmt.cond);
        if (wide) {
            // The offset from min is range-checked in i64 before it is wrapped
            // for br_table: wrapping first would map min + k*2^32 onto min.
            int offLocal = allocRawLocal(WasmVM::ValueType::i64);
            if (minV != 0) {
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)minV});
                emit(WasmVM::Instr::I64_sub{});
            }
            emit(WasmVM::Instr::Local_tee{(WasmVM::index_t)offLocal});
            emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)(maxV - minV)});
            emit(WasmVM::Instr::I64_gt_u{});
            emit(WasmVM::Instr::Br_if{(WasmVM::index_t)defaultBrIdx});
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)offLocal});
            emit(WasmVM::Instr::I32_wrap_i64{});
        } else if (minV != 0) {
            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)minV});
            emit(WasmVM::Instr::I32_sub{});
        }
        WasmVM::Instr::Br_table bt;
        long long tableLen = (maxV - minV + 1);
        bt.indices.reserve((size_t)tableLen + 1);
        // Build value→segment lookup for quick mapping
        std::unordered_map<long long, int> valToSeg;
        for (const auto& c : cases) valToSeg[c.value] = c.segmentIdx;
        for (long long v = minV; v <= maxV; ++v) {
            auto it = valToSeg.find(v);
            if (it != valToSeg.end()) {
                bt.indices.push_back((WasmVM::index_t)segBrIdx(it->second));
            } else {
                bt.indices.push_back((WasmVM::index_t)defaultBrIdx);
            }
        }
        bt.indices.push_back((WasmVM::index_t)defaultBrIdx);
        emit(bt);
    } else {
        // Sparse: stash value in a local, chain `local.get; const; eq; br_if`,
        // in the width of the controlling expression.
        emitExpr(stmt.cond);
        int valLocal = allocRawLocal(wide ? WasmVM::ValueType::i64 : WasmVM::ValueType::i32);
        emit(WasmVM::Instr::Local_set{(WasmVM::index_t)valLocal});
        for (const auto& c : cases) {
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)valLocal});
            if (wide) {
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)c.value});
                emit(WasmVM::Instr::I64_eq{});
            } else {
                emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)c.value});
                emit(WasmVM::Instr::I32_eq{});
            }
            emit(WasmVM::Instr::Br_if{(WasmVM::index_t)segBrIdx(c.segmentIdx)});
        }
        // #167: a nested label sets the pending target to its id, then
        // branches to the segment holding its enclosing statement.
        int nestedDefault = -1;
        for (size_t i = 0; i < nested.size(); ++i) {
            if (nested[i].isDefault) { nestedDefault = (int)i; continue; }
            emit(WasmVM::Instr::Local_get{(WasmVM::index_t)valLocal});
            if (wide) {
                emit(WasmVM::Instr::I64_const{(WasmVM::i64_t)nested[i].value});
                emit(WasmVM::Instr::I64_eq{});
            } else {
                emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)nested[i].value});
                emit(WasmVM::Instr::I32_eq{});
            }
            emit(WasmVM::Instr::If{std::nullopt});
            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)nestedId[i]});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)ensureGotoTargetLocal()});
            emit(WasmVM::Instr::Br{(WasmVM::index_t)segBrIdx(nested[i].segmentIdx)});
            emit(WasmVM::Instr::End{});
        }
        if (nestedDefault >= 0) {
            emit(WasmVM::Instr::I32_const{(WasmVM::i32_t)nestedId[nestedDefault]});
            emit(WasmVM::Instr::Local_set{(WasmVM::index_t)ensureGotoTargetLocal()});
            emit(WasmVM::Instr::Br{(WasmVM::index_t)segBrIdx(nested[nestedDefault].segmentIdx)});
        } else {
            emit(WasmVM::Instr::Br{(WasmVM::index_t)defaultBrIdx});
        }
    }

    // #276: declarations before the first case label whose statements were
    // dropped. Both dispatches above end in an unconditional branch, so this
    // code is never executed: the names are declared for the segments below,
    // and their initializers are not run (6.8.4.2p7 example).
    for (const auto& item : preLabelDecls) emitBlockItem(item);

    // Close case blocks in source order: after end of segment 0's wrapping
    // block, emit body 0; then end of segment 1's block, body 1; etc.
    for (int i = 0; i < N; ++i) {
        emit(WasmVM::Instr::End{});  // close segment i's block
        if (!segEntries[i].empty()) {
            // #275: route a pending target to the statement holding its label;
            // with no target pending (case dispatch, fall-through) it runs the
            // statements in order.
            emitGotoDispatch(segments[i].body);
            continue;
        }
        for (const auto& item : segments[i].body) {
            emitBlockItem(item);
        }
    }
    // #294: falling off the end of the body leaves the scope of a VLA declared
    // in it (only after the last case label, 6.8.4.2p2).
    emitVlaRestoreTo(controlFlowStack_.top().breakVla);
    vlaLive_.resize(std::min(vlaLive_.size(), controlFlowStack_.top().breakVla));

    popControlFlow();
    emit(WasmVM::Instr::End{});  // close outer break block
    if (bodyScope) symbolTable_.popScope();
}

WasmVM::ValueType FunctionCodegen::getExprType(const wvmcc::parser::ExprPtr& expr) const {
    // Best-effort: if we can derive a TypeNode, map it. Otherwise fall back to
    // i32 — the historical default that keeps int-only paths working.
    if (auto tn = getExprTypeNode(expr)) {
        return typeMap_.toWasmType(tn);
    }
    return WasmVM::ValueType::i32;
}

wvmcc::parser::TypeNodePtr FunctionCodegen::getExprTypeNode(const wvmcc::parser::ExprPtr& expr) const {
    if (!expr) return nullptr;
    using K = wvmcc::parser::Expr::Kind;

    switch (expr->kind) {
    case K::Float: {
        const auto& fl = static_cast<const wvmcc::parser::FloatLiteral&>(*expr);
        auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        tn->simple.push_back(fl.isFloat
            ? wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Float
            : wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Double);
        return tn;
    }
    case K::Integer: {
        // Must agree with emitIntegerLiteral's width (6.4.4.1): an unsigned
        // literal is 32-bit (i32) up to UINT32_MAX; a signed literal up to
        // INT32_MAX. An L/LL suffix forces the 64-bit (long) form. Disagreement
        // here would make callers insert a spurious i32<->i64 conversion.
        using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
        const auto& il = static_cast<const wvmcc::parser::IntegerLiteral&>(*expr);
        bool isLong = il.isUnsigned
                          ? (std::uint64_t)il.value > 0xFFFFFFFFULL
                          : (il.value > std::numeric_limits<int32_t>::max()
                             || il.value < std::numeric_limits<int32_t>::min());
        for (char c : il.raw) {
            if (c == 'l' || c == 'L') { isLong = true; break; }
        }
        auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        if (il.isUnsigned) tn->simple.push_back(STS::Unsigned);
        tn->simple.push_back(isLong ? STS::Long : STS::Int);
        return tn;
    }
    case K::Char: {
        auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        // #168: a prefixed constant has type wchar_t, char16_t or char32_t.
        const auto& cl = static_cast<const wvmcc::parser::CharLiteral&>(*expr);
        if (cl.prefix) {
            tn->simple = wvmcc::parser::literalElementSpecs(cl.prefix);
            return tn;
        }
        tn->simple.push_back(
            wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
        return tn;
    }
    case K::String: {
        // String literals decay to a pointer to their element type (`char *`;
        // #168: char16_t/char32_t/wchar_t for u""/U""/L"").
        const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(*expr);
        auto charTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        charTn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        charTn->simple = wvmcc::parser::literalElementSpecs(sl.prefix);
        auto ptrTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        ptrTn->kind = wvmcc::parser::TypeNode::Kind::Pointer;
        ptrTn->pointee = charTn;
        return ptrTn;
    }
    case K::CompoundLiteral: {
        // A compound literal has the type named by its `(type-name)`.
        const auto& cl = static_cast<const wvmcc::parser::CompoundLiteral&>(*expr);
        return cl.type;
    }
    case K::Sizeof:
    case K::AlignOf: {
        // Result is size_t — `unsigned long` (i64 on wasm64).
        auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        tn->simple.push_back(
            wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Unsigned);
        tn->simple.push_back(
            wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Long);
        return tn;
    }
    case K::Binary: {
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*expr);
        // Comma operator (6.5.17): the result has the type/value of the right
        // operand.
        if (b.op == ",") return getExprTypeNode(b.rhs);
        // Comparison and logical ops yield int.
        static const std::unordered_set<std::string> compareOps = {
            "==", "!=", "<", ">", "<=", ">=", "&&", "||"
        };
        if (compareOps.count(b.op)) {
            auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
            tn->simple.push_back(wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
            return tn;
        }
        // Plain and compound assignment yield the lhs type.
        if (b.op == "=" || (b.op.size() >= 2 && b.op.back() == '='
                            && b.op != "==" && b.op != "!="
                            && b.op != "<=" && b.op != ">="))
            return getExprTypeNode(b.lhs);
        // Pointer arithmetic (6.5.6): `ptr ± int` (and `int + ptr`) yields the
        // pointer's type, NOT a plain integer. Returning the pointer type is
        // what lets a following deref pick the correct load width — e.g.
        // `*(charptr + 1)` must do an 8-bit load, not the i32 default. (`ptr -
        // ptr` yields ptrdiff_t and falls through to the integer path below.)
        // Resolve both operand types ONCE and reuse them across the pointer /
        // shift / arithmetic paths below. Previously the `+`/`-` pointer check
        // recomputed them and then the arithmetic path recomputed them again,
        // so each binary node evaluated its operands' types twice — making a
        // chain like `a + b + c + … + z` cost O(2^N), i.e. a long sum (such as
        // a 127-term expression) was effectively un-compilable.
        auto lt = getExprTypeNode(b.lhs);
        auto rt = getExprTypeNode(b.rhs);
        if (b.op == "+" || b.op == "-") {
            auto decayToPtr = [](wvmcc::parser::TypeNodePtr t)
                -> wvmcc::parser::TypeNodePtr {
                while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified)
                    t = t->pointee;
                if (!t) return nullptr;
                if (t->kind == wvmcc::parser::TypeNode::Kind::Pointer) return t;
                if (t->kind == wvmcc::parser::TypeNode::Kind::Array) {
                    auto p = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                    p->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                    p->pointee = t->element;
                    return p;
                }
                return nullptr;
            };
            auto lp = decayToPtr(lt);
            auto rp = decayToPtr(rt);
            if (b.op == "+") {
                if (lp) return lp;            // ptr + int
                if (rp) return rp;            // int + ptr
            } else {                          // b.op == "-"
                if (lp && !rp) return lp;     // ptr - int
            }
        }
        // Shift operators (6.5.7p3): the result type is the *promoted left
        // operand* type; the usual arithmetic conversions are NOT performed, so
        // the right operand's (possibly wider) type is irrelevant. sizeof
        // observes this — `sizeof(int << longlong)` is sizeof(int)
        // (LANG-6.5.7-07).
        if (b.op == "<<" || b.op == ">>") {
            if (lt && typeMap_.toWasmType(lt) == WasmVM::ValueType::i32
                && (typeMap_.byteSize(lt) < 4 || isIntPromotedBitfield(b.lhs))) {
                auto promoted = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                promoted->kind = wvmcc::parser::TypeNode::Kind::Builtin;
                promoted->simple.push_back(
                    wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                return promoted;
            }
            return lt;
        }
        // Arithmetic / bitwise: usual arithmetic conversions on operand types
        // (lt/rt resolved above); pick the "wider" of the two.
        auto lvt = lt ? typeMap_.toWasmType(lt) : WasmVM::ValueType::i32;
        auto rvt = rt ? typeMap_.toWasmType(rt) : WasmVM::ValueType::i32;
        auto common = arithCommonType(lvt, rvt);
        // Preserve unsignedness (6.3.1.8): for integer commons, the result is
        // unsigned when an operand *at the common width* is unsigned. (When only
        // the narrower operand is unsigned, the wider signed type represents all
        // its values and the result stays signed.) Dropping this made e.g.
        // `unsigned long + unsigned long` report signed `long`, so a following
        // `>>` wrongly chose an arithmetic (shr_s) shift.
        // A sub-int unsigned operand (`unsigned char`, `unsigned short`,
        // `char16_t`, `_Bool`) promotes to `int` (6.3.1.1p2) and does not
        // count: `uc + -2` is `int` (#316).
        bool resultUnsigned = false;
        if (common == WasmVM::ValueType::i32 || common == WasmVM::ValueType::i64) {
            bool lUns = lt && typeMap_.isUnsignedScalarInteger(lt) && typeMap_.byteSize(lt) >= 4
                        && !isIntPromotedBitfield(b.lhs);
            bool rUns = rt && typeMap_.isUnsignedScalarInteger(rt) && typeMap_.byteSize(rt) >= 4
                        && !isIntPromotedBitfield(b.rhs);
            resultUnsigned = (lvt == common && lUns) || (rvt == common && rUns);
        }
        auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
        if (resultUnsigned) tn->simple.push_back(STS::Unsigned);
        switch (common.kind) {
            case WasmVM::ValueType::f64: tn->simple.push_back(STS::Double); break;
            case WasmVM::ValueType::f32: tn->simple.push_back(STS::Float);  break;
            case WasmVM::ValueType::i64: tn->simple.push_back(STS::Long);   break;
            default:                     tn->simple.push_back(STS::Int);    break;
        }
        return tn;
    }
    case K::Cast: {
        const auto& c = static_cast<const wvmcc::parser::CastExpr&>(*expr);
        return c.type;
    }
    case K::GenericSelection: {
        // The result type is that of the selected association's expression.
        const auto& g = static_cast<const wvmcc::parser::GenericSelectionExpr&>(*expr);
        auto chosen = selectGenericAssociation(g);
        return chosen ? getExprTypeNode(chosen) : nullptr;
    }
    case K::Ternary: {
        const auto& t = static_cast<const wvmcc::parser::TernaryExpr&>(*expr);
        // Result is the common-arithmetic type of the two branches. The
        // codegen path (case K::Ternary in emitExpr) converts both branches to
        // the wider WasmVM value type, so this must agree: return whichever
        // branch yields the wider type. Mismatching here makes the consumer
        // (e.g. an assignment store) expect the wrong stack type and fail
        // module validation (LANG-6.5.15-02).
        auto th = getExprTypeNode(t.thenExpr);
        auto el = getExprTypeNode(t.elseExpr);
        if (!th) return el;
        if (!el) return th;
        // Rank value types widest-first: f64 > f32 > i64 > i32.
        auto rank = [](WasmVM::ValueType vt) -> int {
            switch (vt.kind) {
            case WasmVM::ValueType::f64: return 3;
            case WasmVM::ValueType::f32: return 2;
            case WasmVM::ValueType::i64: return 1;
            default:                     return 0;
            }
        };
        auto result = rank(typeMap_.toWasmType(el)) > rank(typeMap_.toWasmType(th)) ? el : th;
        // Two integer branches of the same width: the usual arithmetic
        // conversions make the result unsigned when either promoted operand is
        // (6.3.1.8) — `c ? -1 : u` is `unsigned int`, not the then-branch's
        // `int` (#158). A sub-int unsigned type promotes to `int`, so only an
        // unsigned type at least int-wide counts. A pointer branch keeps its
        // type (`c ? p : 0UL` is a pointer).
        auto isIntegerNode = [](wvmcc::parser::TypeNodePtr n) {
            while (n && n->kind == wvmcc::parser::TypeNode::Kind::Qualified) n = n->pointee;
            return n && (n->kind == wvmcc::parser::TypeNode::Kind::Builtin
                         || n->kind == wvmcc::parser::TypeNode::Kind::Enum);
        };
        auto unsignedAfterPromotion = [&](const wvmcc::parser::TypeNodePtr& n) {
            return typeMap_.isUnsignedScalarInteger(n) && typeMap_.byteSize(n) >= 4;
        };
        // #325: a bit-field arm narrower than int promotes to int even when
        // declared `unsigned int`.
        const bool thU = unsignedAfterPromotion(th) && !isIntPromotedBitfield(t.thenExpr);
        const bool elU = unsignedAfterPromotion(el) && !isIntPromotedBitfield(t.elseExpr);
        if (rank(typeMap_.toWasmType(el)) == rank(typeMap_.toWasmType(th))
            && rank(typeMap_.toWasmType(th)) <= 1
            && isIntegerNode(th) && isIntegerNode(el)) {
            if (elU && !thU) {
                result = el;
            } else if (!thU && !elU && typeMap_.isUnsignedScalarInteger(result)
                       && typeMap_.byteSize(result) >= 4) {
                // Only a promoted bit-field arm is unsigned here: the result
                // is int.
                auto promoted = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                promoted->kind = wvmcc::parser::TypeNode::Kind::Builtin;
                promoted->simple.push_back(
                    wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                return promoted;
            }
        }
        // Usual arithmetic conversions integer-promote sub-int operands: when
        // both branches are integers narrower than int (char/short/_Bool), the
        // result type is int, not the narrow type (6.5.15p5, 6.3.1.1). sizeof
        // observes this (LANG-6.5.15-02). Pointers are i64, so this only
        // catches genuine narrow integers.
        if (result && typeMap_.toWasmType(result) == WasmVM::ValueType::i32 &&
            typeMap_.byteSize(result) < 4) {
            auto promoted = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            promoted->kind = wvmcc::parser::TypeNode::Kind::Builtin;
            promoted->simple.push_back(
                wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
            return promoted;
        }
        return result;
    }
    case K::Call: {
        const auto& call = static_cast<const wvmcc::parser::CallExpr&>(*expr);
        if (call.vaArgType) return call.vaArgType; // __builtin_va_arg
        if (call.callee && call.callee->kind == K::Ident) {
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*call.callee);
            if (isMemoryBuiltin(id.name)) return makeLongTypeNode(); // #162
            auto fs = symbolTable_.lookupFunction(id.name);
            if (fs && fs->type) return fs->type;
        }
        // A call through a pointer — a parameter, a local, a member, an
        // element — has the pointee function's return type (6.5.2.2p5). Walk
        // the callee's type the way emitIndirectCall does for the call_indirect
        // signature. Answering nothing here made every consumer fall back to
        // int, so a 64-bit or floating result failed validation (#128).
        {
            auto ct = getExprTypeNode(call.callee);
            if (ct && ct->kind == wvmcc::parser::TypeNode::Kind::Pointer) ct = ct->pointee;
            if (ct && ct->kind == wvmcc::parser::TypeNode::Kind::Function) return ct->element;
        }
        return nullptr;
    }
    case K::Ident: {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*expr);
        // C 6.4.2.2: __func__ has type `const char[]`, decaying to `char *`
        // (an i64 pointer) — matching emitIdentifierExpr's string-pointer emit.
        if (id.name == "__func__" && !symbolTable_.lookup(id.name).has_value()) {
            auto charTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            charTn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
            charTn->simple.push_back(
                wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Char);
            auto ptrTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            ptrTn->kind = wvmcc::parser::TypeNode::Kind::Pointer;
            ptrTn->pointee = charTn;
            return ptrTn;
        }
        auto sym = symbolTable_.lookup(id.name);
        if (sym) {
            return std::visit([](const auto& info) -> wvmcc::parser::TypeNodePtr {
                return info.type;
            }, *sym);
        }
        // #79: a bare function name decays to a pointer-to-function value
        // (tagged-i64 funcref-table slot). Synthesize a proper
        // pointer-to-function type (FuncSymbol::type is the return type, stored
        // as the Function node's element) so assignment / initialization sees an
        // i64 and applies no spurious conversion — mirroring the `&func` case.
        if (auto fs = symbolTable_.lookupFunction(id.name)) {
            auto fnTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            fnTn->kind = wvmcc::parser::TypeNode::Kind::Function;
            fnTn->element = fs->type; // return type (may be null)
            auto ptr = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            ptr->kind = wvmcc::parser::TypeNode::Kind::Pointer;
            ptr->pointee = fnTn;
            return ptr;
        }
        // #335: an enumeration constant has type int (6.4.4.3p2) — the type
        // emitIdentifierExpr's fold gives it (I32_const).
        if (moduleCg_ && moduleCg_->lookupEnumConstant(id.name)) {
            auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
            tn->simple.push_back(
                wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
            return tn;
        }
        return nullptr;
    }
    case K::Unary: {
        const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*expr);
        if (u.op == "*") {
            auto rhsType = getExprTypeNode(u.rhs);
            if (rhsType && rhsType->kind == wvmcc::parser::TypeNode::Kind::Pointer)
                return rhsType->pointee;
            // An array operand decays to a pointer to its first element
            // (6.3.2.1p3) before `*` applies, so `**p` with `p` a pointer to
            // an array names an element (#136). The emission side already
            // treated the array as its own address (#134); this is the type
            // side of the same rule.
            if (rhsType && rhsType->kind == wvmcc::parser::TypeNode::Kind::Array)
                return rhsType->element;
            // `*` on a function designator yields the function again
            // (6.3.2.1p4 converts it back to a pointer first), so `**fp` has
            // the type of `*fp` (#143).
            if (rhsType && rhsType->kind == wvmcc::parser::TypeNode::Kind::Function)
                return rhsType;
        }
        // Arithmetic / bitwise unary ops (+ - ~) apply the integer promotions
        // (6.5.3.3): a sub-int operand (char/short/_Bool) yields int. sizeof
        // observes this — `sizeof(+(char)x)` is sizeof(int) (LANG-6.3.1.1-02).
        if (u.op == "-" || u.op == "+" || u.op == "~") {
            auto t = getExprTypeNode(u.rhs);
            if (t && typeMap_.toWasmType(t) == WasmVM::ValueType::i32
                && (typeMap_.byteSize(t) < 4 || isIntPromotedBitfield(u.rhs))) {
                auto promoted = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                promoted->kind = wvmcc::parser::TypeNode::Kind::Builtin;
                promoted->simple.push_back(
                    wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                return promoted;
            }
            return t;
        }
        // ++/-- keep the operand's (lvalue) type — no promotion.
        if (u.op == "++" || u.op == "--") {
            return getExprTypeNode(u.rhs);
        }
        if (u.op == "!") {
            auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
            tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
            tn->simple.push_back(
                wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Int);
            return tn;
        }
        if (u.op == "&") {
            auto rhsType = getExprTypeNode(u.rhs);
            // M2-L7: `&funcname` decays to a pointer-to-function. With the
            // funcref switch, `toWasmType(Pointer{Function})` is funcref, so
            // synthesize that TypeNode here.
            if (!rhsType && u.rhs && u.rhs->kind == wvmcc::parser::Expr::Kind::Ident) {
                const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*u.rhs);
                if (symbolTable_.lookupFunction(id.name).has_value()) {
                    auto fnTn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                    fnTn->kind = wvmcc::parser::TypeNode::Kind::Function;
                    auto ptr = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                    ptr->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                    ptr->pointee = fnTn;
                    return ptr;
                }
            }
            if (rhsType) {
                auto ptrNode = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
                ptrNode->kind = wvmcc::parser::TypeNode::Kind::Pointer;
                ptrNode->pointee = rhsType;
                return ptrNode;
            }
        }
        return nullptr;
    }
    case K::PostfixUnary: {
        const auto& pu = static_cast<const wvmcc::parser::PostfixUnaryExpr&>(*expr);
        return getExprTypeNode(pu.base); // x++ has the type of x
    }
    case K::Member: {
        const auto& m = static_cast<const wvmcc::parser::MemberExpr&>(*expr);
        auto baseType = getExprTypeNode(m.base);
        if (m.isArrow && baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Pointer)
            baseType = baseType->pointee;
        if (baseType) return typeMap_.getFieldType(baseType, m.member);
        return nullptr;
    }
    case K::Index: {
        const auto& idx = static_cast<const wvmcc::parser::IndexExpr&>(*expr);
        // E1[E2] is *((E1)+(E2)); the pointer/array operand may be either side
        // (`2[a]` == `a[2]`). Mirror emitArrayIndexExpr and pick whichever side
        // is the pointer/array — otherwise `2[a]` yields no type, the access
        // defaults to i32, and a containing comparison mismatches the i64
        // address actually on the stack (LANG-6.5.3.2-03).
        auto baseType = getExprTypeNode(idx.base);
        if (!(baseType && (baseType->kind == wvmcc::parser::TypeNode::Kind::Pointer
                           || baseType->kind == wvmcc::parser::TypeNode::Kind::Array)))
            baseType = getExprTypeNode(idx.index);
        if (baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Pointer)
            return baseType->pointee;
        if (baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Array)
            return baseType->element;
        return nullptr;
    }
    default:
        return nullptr;
    }
}

bool FunctionCodegen::isIntPromotedBitfield(const wvmcc::parser::ExprPtr& expr) const {
    if (!expr || expr->kind != wvmcc::parser::Expr::Kind::Member) return false;
    const auto& m = static_cast<const wvmcc::parser::MemberExpr&>(*expr);
    auto baseType = getExprTypeNode(m.base);
    if (m.isArrow && baseType && baseType->kind == wvmcc::parser::TypeNode::Kind::Pointer)
        baseType = baseType->pointee;
    if (!baseType) return false;
    auto bi = typeMap_.getFieldBitInfo(baseType, m.member);
    // int represents every value of a field narrower than 32 bits. Only
    // int-typed fields (i32) are covered by 6.3.1.1p2; a 32-bit unsigned
    // field keeps `unsigned int`.
    if (!bi.isBitfield || bi.bitWidth >= 32) return false;
    auto fieldType = typeMap_.getFieldType(baseType, m.member);
    return fieldType && typeMap_.toWasmType(fieldType) == WasmVM::ValueType::i32;
}

} // namespace wvmcc::codegen
