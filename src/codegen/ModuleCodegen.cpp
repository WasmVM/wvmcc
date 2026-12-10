#include <cstdint>
#include "ModuleCodegen.hpp"
#include "../WasmTypes.hpp"
#include "FunctionCodegen.hpp"
#include "StartWrapper.hpp"
#include "../parser/ConstExprEval.hpp"
#include "../parser/ASTVisitor.hpp"
#include <stdexcept>
#include <cstring>
#include <cmath>
#include <algorithm>

namespace wvmcc::codegen {

ModuleCodegen::ModuleCodegen(const wvmcc::parser::Semantic& semantic)
    : semantic_(semantic) {
    // Let TypeMap resolve typedef-name struct-member types (FILE *, size_t, …)
    // via the semantic typedef table.
    typeMap_.setSemantic(&semantic_);
}

void ModuleCodegen::drainPendingAddrSites(size_t dataIdx,
                                          const std::vector<PendingAddrSite>& sites) {
    for (const auto& s : sites) {
        if (!s.sym.empty())  dataSegSymRelocs_.push_back({dataIdx, s.byteOffset, s.sym});
        else if (s.isFuncPtr) dataSegFuncPtrRelocs_.push_back({dataIdx, s.byteOffset});
        else                 dataSegDataRelocs_.push_back({dataIdx, s.byteOffset});
    }
}

void ModuleCodegen::replaceRelocations(std::vector<Relocation> code,
                                       std::vector<FuncPtrReloc> funcPtrs,
                                       std::vector<DataSegReloc> dataSegData,
                                       std::vector<DataSegReloc> dataSegFuncPtrs,
                                       std::vector<DataSegSymReloc> dataSegSyms) {
    relocations_ = std::move(code);
    funcPtrRelocs_ = std::move(funcPtrs);
    dataSegDataRelocs_ = std::move(dataSegData);
    dataSegFuncPtrRelocs_ = std::move(dataSegFuncPtrs);
    dataSegSymRelocs_ = std::move(dataSegSyms);
}

void ModuleCodegen::remapCodeFuncInfo(
    const std::vector<std::optional<WasmVM::index_t>>& functionMap) {
    if (functionMap.empty()) return;
    std::unordered_map<size_t, CodeFuncInfo> remapped;
    for (auto& [index, info] : codeFuncInfo_) {
        if (index < functionMap.size() && functionMap[index]) {
            remapped.emplace(*functionMap[index], std::move(info));
        }
    }
    codeFuncInfo_ = std::move(remapped);
}

WasmVM::WasmModule ModuleCodegen::generate(const wvmcc::parser::TranslationUnitPtr& tu) {
    module_ = WasmVM::WasmModule{};
    nextFuncIndex_ = 0;
    localNames_.clear();          // #339
    guardGlobalNames_.clear();
    dataNames_.clear();
    funcTypeIdx_.clear();
    funcTableSlots_.clear();
    funcPtrRelocs_.clear();
    dataSegDataRelocs_.clear();
    dataSegFuncPtrRelocs_.clear();
    dataSegSymRelocs_.clear();
    pendingAddrSites_.clear();
    hasMain_ = false;
    mainHasArgv_ = false;
    mainFuncIndex_ = -1;
    sysProcArgcIdx_ = sysProcArgvLenIdx_ = sysProcArgvIdx_ = sysProcExitIdx_ = -1;

    setupMemory();
    setupGlobals();

    // Detect main() and (in freestanding mode) inject sys_proc imports before
    // any user functions are registered, so the sys_proc imports occupy
    // function indices 0..3.
    //
    // In linkable mode (M2-D) the start wrapper is synthesized by the
    // linker's crt0 — this TU just emits its own functions and lets the
    // linker discover `main` by name.
    scanForMain(tu);
    const bool emitWrapperHere = hasMain_ && compileMode_ == CompileMode::Freestanding;
    if (emitWrapperHere) {
        injectSysProcImports();
    }

    symbolTable_.pushScope();
    firstPass(tu);
    scanMemoryBuiltins(tu);
    // #333: a wvmcc_memspace(N) claim declares memory N for this TU, as a
    // __builtin_wvmcc_memory_grow(N, ...) call does (mem[1] always exists).
    for (uint8_t n : tu->memspaceClaims)
        if (n >= 2) ensureMemory(n);
    // All global imports are now known — materialize exported data-address
    // globals so they occupy the first defined-global slots (before any guard
    // globals allocated during secondPass).
    materializeExportedDataGlobals();
    // Linkable mode: declare env.__memory_N imports for any wvmcc_memidx(N)
    // placements discovered during firstPass (crt0 makes them local memories).
    materializeMemoryImports();
    secondPass(tu);
    if (compileMode_ == CompileMode::Freestanding) {
        // #300: the helper's reserved index is the next defined function.
        WasmVM::index_t funcImports = 0;
        for (const auto& imp : module_.imports)
            if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++funcImports;
        if ((WasmVM::index_t)stackGrowFuncIdx_ == funcImports + module_.funcs.size()) {
            module_.funcs.push_back(startwrapper::makeStackGrowFunc(module_, 1));
        } else {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "internal error: the shadow-stack grow helper's function index is not the next one";
            diagnostics_.push_back(std::move(d));
        }
    }
    // #79: now that every function-pointer value has interned its table slot,
    // emit the funcref table + element segment that call_indirect dispatches
    // through (the linker merges per-TU tables when combining objects).
    emitFuncTable();
    symbolTable_.popScope();

    if (compileMode_ == CompileMode::Freestanding) {
        finalizeFreestandingHeapBase();
        applyMemoryMaxPages();
    } else {
        emitLinkableDataTopMarker();
    }

    if (emitWrapperHere) {
        emitStartWrapper();
    }

    fillNames();
    return module_;
}

// #339: the name section. Each name is one wvmcc already uses for the thing
// (decided 2026-11-21): an import's or export's name, a C identifier, a data
// symbol's name, or `$fp` for the frame pointer. Types, labels, fields, type
// and tag parameters, the funcref table and the element segment get none, and
// neither do the compiler's other locals. A -c object has no module name; the
// driver sets it for a linked module.
void ModuleCodegen::fillNames() {
    WasmVM::WasmNames& names = module_.names;
    names = WasmVM::WasmNames{};

    WasmVM::index_t funcImports = 0, globalImports = 0, memImports = 0, tagImports = 0;
    for (const auto& imp : module_.imports) {
        if (std::holds_alternative<WasmVM::index_t>(imp.desc)) {
            names.funcs[funcImports++] = imp.name;
        } else if (std::holds_alternative<WasmVM::GlobalType>(imp.desc)) {
            names.globals[globalImports++] = imp.name;
        } else if (std::holds_alternative<WasmVM::MemType>(imp.desc)) {
            names.mems[memImports++] = imp.name;
        } else if (std::holds_alternative<WasmVM::TagType>(imp.desc)) {
            names.tags[tagImports++] = imp.name;
        }
    }

    // Exports name what codegen synthesized itself (the start wrapper, the
    // address-globals, a defined longjmp tag); the first export of an item wins.
    auto exportName = [&](WasmVM::WasmExport::DescType kind, WasmVM::index_t index)
        -> const std::string* {
        for (const auto& ex : module_.exports)
            if (ex.desc == kind && ex.index == index) return &ex.name;
        return nullptr;
    };

    for (size_t i = 0; i < module_.funcs.size(); ++i) {
        const WasmVM::index_t idx = funcImports + (WasmVM::index_t)i;
        if (auto it = codeFuncInfo_.find(i); it != codeFuncInfo_.end() && !it->second.name.empty()) {
            names.funcs[idx] = it->second.name;
        } else if (const std::string* n = exportName(WasmVM::WasmExport::DescType::func, idx)) {
            names.funcs[idx] = *n;
        } else if (stackGrowFuncIdx_ >= 0 && idx == (WasmVM::index_t)stackGrowFuncIdx_) {
            names.funcs[idx] = startwrapper::kStackGrowName;
        }
        if (auto it = localNames_.find((WasmVM::index_t)i); it != localNames_.end() && !it->second.empty()) {
            names.locals[idx] = it->second;
        }
    }

    for (size_t i = 0; i < module_.globals.size(); ++i) {
        const WasmVM::index_t idx = globalImports + (WasmVM::index_t)i;
        if (auto it = guardGlobalNames_.find(idx); it != guardGlobalNames_.end()) {
            names.globals[idx] = it->second;
        } else if (const std::string* n = exportName(WasmVM::WasmExport::DescType::global, idx)) {
            names.globals[idx] = *n;
        } else if (compileMode_ == CompileMode::Freestanding && (int)idx == stackPtrGlobalIdx_) {
            names.globals[idx] = "__stack_pointer";
        } else if (compileMode_ == CompileMode::Freestanding && (int)idx == heapBaseGlobalIdx_) {
            names.globals[idx] = "__heap_base";
        }
    }

    // Defined memories (freestanding): named like the imports a linkable
    // object declares for them, `env.__linear_memory` / `env.__stack_memory` /
    // `env.__memory_N`.
    for (size_t i = 0; i < module_.mems.size(); ++i) {
        const WasmVM::index_t idx = memImports + (WasmVM::index_t)i;
        names.mems[idx] = idx == 0 ? "__linear_memory"
                        : idx == 1 ? "__stack_memory"
                        : "__memory_" + std::to_string(idx);
    }

    for (size_t i = 0; i < module_.tags.size(); ++i) {
        const WasmVM::index_t idx = tagImports + (WasmVM::index_t)i;
        if (const std::string* n = exportName(WasmVM::WasmExport::DescType::tag, idx)) {
            names.tags[idx] = *n;
        }
    }

    for (const auto& [idx, name] : dataNames_) {
        if (idx < module_.datas.size() && !name.empty()) names.datas[idx] = name;
    }
}

size_t ModuleCodegen::internFuncTableSlot(const std::string& name) {
    auto it = funcTableSlots_.find(name);
    if (it != funcTableSlots_.end()) return it->second;
    size_t slot = funcTableSlots_.size();
    funcTableSlots_.emplace(name, slot);
    return slot;
}

std::optional<WasmVM::index_t> ModuleCodegen::getFuncTypeIdx(const std::string& name) const {
    auto it = funcTypeIdx_.find(name);
    if (it == funcTypeIdx_.end()) return std::nullopt;
    return it->second;
}

WasmVM::index_t ModuleCodegen::importedGlobalCount() const {
    WasmVM::index_t n = 0;
    for (const auto& imp : module_.imports) {
        if (std::holds_alternative<WasmVM::GlobalType>(imp.desc)) ++n;
    }
    return n;
}

void ModuleCodegen::materializeExportedDataGlobals() {
    // Called after firstPass, before any defined global (guard globals) is
    // allocated, so these address-globals are the first defined globals and
    // their indices are stable.
    for (const auto& [name, addr] : exportedDataGlobals_) {
        WasmVM::WasmGlobal g;
        g.type = WasmVM::GlobalType{WasmVM::GlobalType::constant, WasmVM::ValueType::i64};
        g.init = WasmVM::Instr::I64_const{(WasmVM::i64_t)addr};
        module_.globals.push_back(g);
        WasmVM::index_t gidx = importedGlobalCount()
                             + (WasmVM::index_t)(module_.globals.size() - 1);

        WasmVM::WasmExport ex;
        ex.name = name;
        ex.desc = WasmVM::WasmExport::DescType::global;
        ex.index = gidx;
        module_.exports.push_back(ex);
        linkOnlyExports_.push_back(name);
    }
}

WasmVM::index_t ModuleCodegen::allocateGuardGlobal(const std::string& name) {
    WasmVM::WasmGlobal g;
    g.type = WasmVM::GlobalType{WasmVM::GlobalType::variable, WasmVM::ValueType::i32};
    g.init = WasmVM::Instr::I32_const{0};
    module_.globals.push_back(g);
    // Defined globals are indexed after all imported globals.
    const WasmVM::index_t idx = importedGlobalCount() + (WasmVM::index_t)(module_.globals.size() - 1);
    guardGlobalNames_[idx] = name;   // #339
    return idx;
}

size_t ModuleCodegen::allocateStaticStorage(size_t size, size_t align) {
    return dataAllocator_.allocate(size, align);
}

void ModuleCodegen::finalizeFreestandingHeapBase() {
    namespace sw = wvmcc::codegen::startwrapper;
    // Round up the post-data top to 8 bytes so callers can rely on
    // __heap_base being i64-aligned. Patch the slot reserved in setupGlobals.
    size_t top = dataAllocator_.currentTop();
    top = (top + 7u) & ~size_t{7};
    if (heapBaseGlobalIdx_ >= 0
        && heapBaseGlobalIdx_ < (int)module_.globals.size()) {
        module_.globals[heapBaseGlobalIdx_].init =
            WasmVM::Instr::I64_const{(WasmVM::i64_t)top};
    }
    // #99: size mem[0] to hold all static data, including .bss objects (which
    // emit no data segment, so `top` — derived from currentTop() — is the only
    // signal of their extent). The default min is 1 page; a TU with > 64 KiB of
    // static data otherwise exceeds the declared memory.
    if (!module_.mems.empty()) {
        uint64_t pages = ((uint64_t)top + 0xFFFFu) / 0x10000u;
        if (pages < 1) pages = 1;
        if ((uint64_t)module_.mems[0].min < pages)
            module_.mems[0].min = (decltype(module_.mems[0].min))pages;
    }
    // #300: mem[1] (the shadow stack) starts at one page and grows on demand;
    // __stack_pointer starts at 0 and the stack grows upward.
    if (stackPtrGlobalIdx_ >= 0
        && stackPtrGlobalIdx_ < (int)module_.globals.size()) {
        module_.globals[stackPtrGlobalIdx_].init = WasmVM::Instr::I64_const{0};
    }
}

void ModuleCodegen::emitLinkableDataTopMarker() {
    // #99: .bss objects (uninitialized statics) consume address space via
    // dataAllocator_ but emit no data segment, so the linker — which sizes
    // mem[0] and __heap_base from data-segment extents — cannot see them. Emit a
    // 1-byte zero segment at the top of the static region so the true top
    // (including .bss) appears as a data segment. The existing per-TU data
    // rebasing in ModuleMerge shifts this marker like any other segment, and the
    // byte lands below __heap_base in the static region's tail padding (harmless;
    // linear memory is zero-initialized anyway).
    size_t top = dataAllocator_.currentTop();
    // currentTop starts at 8 (null-pointer sentinel). top == 8 means the TU has
    // no static objects, so the 1-page default and existing extent scan suffice
    // — skip, to avoid perturbing the merge's data rebasing for code-only TUs.
    if (top <= 8) return;
    WasmVM::WasmData seg;
    seg.mode.type = WasmVM::WasmData::DataMode::Mode::active;
    seg.mode.memidx = 0;
    seg.mode.offset = WasmVM::Instr::I64_const{(WasmVM::i64_t)top};
    seg.init = std::vector<std::byte>(1, std::byte{0});
    module_.datas.push_back(std::move(seg));
}

bool ModuleCodegen::emitStaticInitSegment(size_t addr, size_t size, uint8_t memidx,
                                          const wvmcc::parser::TypeNodePtr& type,
                                          const wvmcc::parser::InitializerPtr& init,
                                          const std::string& name) {
    // Mirrors the file-scope object path (registerGlobalVar): encode the
    // constant initializer into bytes and emit an active data segment. C
    // requires static-storage-duration initializers to be constant (6.7.9p4),
    // so a load-time data segment is always observably correct and lets the
    // linker rebase/size the object like any other static datum.
    if (!init) return false;
    std::vector<std::byte> bytes(size, std::byte{0});
    pendingAddrSites_.clear();
    if (!encodeConstInit(type, init, 0, bytes)) {
        // #171: the caller falls back to run-time initialization, as for any
        // initializer this encoder does not take, so the refusal is not an error.
        pendingAddrSites_.clear(); return false;
    }
    // All-zero: linear memory starts zeroed, so no segment is needed.
    bool allZero = true;
    for (auto b : bytes) if (b != std::byte{0}) { allZero = false; break; }
    // #220: a site the linker fills in needs its segment even when the
    // addend (all the bytes hold so far) is zero.
    for (const auto& ps : pendingAddrSites_) if (!ps.sym.empty()) allZero = false;
    if (allZero) { pendingAddrSites_.clear(); return true; }

    WasmVM::WasmData seg;
    seg.mode.type = WasmVM::WasmData::DataMode::Mode::active;
    seg.mode.memidx = memidx;
    seg.mode.offset = WasmVM::Instr::I64_const{(WasmVM::i64_t)addr};
    seg.init = std::move(bytes);
    size_t dataIdx = module_.datas.size();
    module_.datas.push_back(std::move(seg));
    dataNames_[(WasmVM::index_t)dataIdx] = name;   // #339
    drainPendingAddrSites(dataIdx, pendingAddrSites_);
    pendingAddrSites_.clear();
    return true;
}

void ModuleCodegen::setupMemory() {
    WasmVM::MemType memTy;
    memTy.min = 1;
    memTy.is64 = true;
    memTy.max = std::nullopt;

    if (compileMode_ == CompileMode::Linkable) {
        // Linkable mode: import both memories from the env module so multiple
        // linked TUs share the same heap (mem[0]) and shadow stack (mem[1]).
        // The linker's synthetic crt0 (M2-L6) provides them.
        WasmVM::WasmImport heap;
        heap.module = "env";
        heap.name = "__linear_memory";
        heap.desc = memTy;
        module_.imports.push_back(heap);

        WasmVM::WasmImport shadow;
        shadow.module = "env";
        shadow.name = "__stack_memory";
        shadow.desc = memTy;
        module_.imports.push_back(shadow);
        return;
    }

    // Freestanding: self-contained — define mem[0] and mem[1] locally.
    module_.mems.push_back(memTy);
    module_.mems.push_back(memTy);
}

bool ModuleCodegen::ensureMemory(uint8_t idx) {
    if (idx > maxDataMemidx_) maxDataMemidx_ = idx;
    if (compileMode_ == CompileMode::Linkable) {
        // Linkable mode: memories are imports, not local definitions. The actual
        // `env.__memory_N` imports are appended after firstPass once the
        // high-water mark is known (materializeMemoryImports); the linker's crt0
        // replaces them with local memories at the same indices. Here we only
        // record that memory `idx` is in use.
        return true;
    }
    // Freestanding: self-contained, so define the memory locally. Wasm memory
    // indices are contiguous, so fill any gap up to `idx`.
    WasmVM::MemType memTy;
    memTy.min = 1;
    memTy.is64 = true;
    memTy.max = std::nullopt;
    while (module_.mems.size() <= idx) module_.mems.push_back(memTy);
    return true;
}

void ModuleCodegen::materializeMemoryImports() {
    // Linkable mode only: for each explicitly-placed memory 2..maxDataMemidx_,
    // import `env.__memory_N` so the object declares the memory it references
    // (memory index N == the high-nibble pointer tag N). The range is filled
    // densely so import order yields contiguous memory indices; the linker's
    // crt0 drops these imports and materializes local memories at the same
    // indices.
    if (compileMode_ != CompileMode::Linkable) return;
    WasmVM::MemType memTy;
    memTy.min = 1;
    memTy.is64 = true;
    memTy.max = std::nullopt;
    for (int n = 2; n <= (int)maxDataMemidx_; ++n) {
        WasmVM::WasmImport imp;
        imp.module = "env";
        imp.name = "__memory_" + std::to_string(n);
        imp.desc = memTy;
        module_.imports.push_back(imp);
    }
}

void ModuleCodegen::scanMemoryBuiltins(const wvmcc::parser::TranslationUnitPtr& tu) {
    struct Scan : wvmcc::parser::ASTVisitor {
        ModuleCodegen& cg;
        explicit Scan(ModuleCodegen& c) : cg(c) {}
        void onCall(const std::shared_ptr<wvmcc::parser::CallExpr>& call) override {
            if (!call || !call->callee || call->args.empty()
                || call->callee->kind != wvmcc::parser::Expr::Kind::Ident) return;
            const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*call->callee);
            if (!FunctionCodegen::isMemoryBuiltin(id.name)) return;
            auto n = call->memoryIndex;   // #322: as Semantic computed it
            if (n && *n >= 2 && *n <= 14) cg.ensureMemory((uint8_t)*n);
        }
    } scan(*this);
    scan.traverseTranslationUnit(tu);
}

void ModuleCodegen::applyMemoryMaxPages() {
    for (const auto& [idx, maxPages] : memoryMaxPages_) {
        auto fail = [&](const std::string& msg) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "--max-memory=" + std::to_string(idx) + ":"
                      + std::to_string(maxPages) + ": " + msg;
            diagnostics_.push_back(std::move(d));
        };
        if (idx >= module_.mems.size()) {
            fail("this module has no memory " + std::to_string(idx));
            continue;
        }
        auto& mem = module_.mems[idx];
        if ((uint64_t)mem.min > maxPages) {
            fail("memory " + std::to_string(idx) + " already needs "
                 + std::to_string((uint64_t)mem.min) + " pages at start-up");
            continue;
        }
        mem.max = (decltype(mem.min))maxPages;
    }
}

void ModuleCodegen::setupGlobals() {
    WasmVM::GlobalType spType{WasmVM::GlobalType::variable, WasmVM::ValueType::i64};
    WasmVM::GlobalType heapBaseType{WasmVM::GlobalType::constant, WasmVM::ValueType::i64};

    if (compileMode_ == CompileMode::Linkable) {
        // Linkable mode: import $__stack_pointer (mut i64) and $__heap_base
        // (const i64) from env. Both initial values are set by the linker's
        // crt0 (M2-L6) after the merged memory layout is known. Imported
        // globals occupy the low global-index slots: __stack_pointer = 0,
        // __heap_base = 1.
        WasmVM::WasmImport spImp;
        spImp.module = "env";
        spImp.name = "__stack_pointer";
        spImp.desc = spType;
        module_.imports.push_back(spImp);
        stackPtrGlobalIdx_ = 0;

        WasmVM::WasmImport hbImp;
        hbImp.module = "env";
        hbImp.name = "__heap_base";
        hbImp.desc = heapBaseType;
        module_.imports.push_back(hbImp);
        heapBaseGlobalIdx_ = 1;
        return;
    }

    // Freestanding: define the stack pointer locally with M1's standalone
    // init value at global 0. Reserve __heap_base at global 1 *now* (init
    // patched in finalizeFreestandingHeapBase once the data layout is final)
    // so its index is stable even when static-local guard globals are
    // appended during secondPass.
    WasmVM::WasmGlobal stackPointerGlobal;
    stackPointerGlobal.type = spType;
    stackPointerGlobal.init = WasmVM::Instr::I64_const{0x10000};
    module_.globals.push_back(stackPointerGlobal);
    stackPtrGlobalIdx_ = 0;

    WasmVM::WasmGlobal heapBaseGlobal;
    heapBaseGlobal.type = heapBaseType;
    heapBaseGlobal.init = WasmVM::Instr::I64_const{0}; // patched in finalize
    module_.globals.push_back(heapBaseGlobal);
    heapBaseGlobalIdx_ = 1;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// #133: the tag longjmp travels on. Payload (i64 jmp_buf address, i32 value);
// the tag's type is that as a function type, the way Wasm spells a tag.
WasmVM::index_t ModuleCodegen::ensureLongjmpTag(bool defining) {
    if (longjmpTagIdx_ >= 0) return (WasmVM::index_t)longjmpTagIdx_;

    WasmVM::FuncType ft;
    ft.params.push_back(WasmVM::ValueType::i64); // jmp_buf address
    ft.params.push_back(WasmVM::ValueType::i32); // value
    WasmVM::index_t typeidx = internFuncType(ft);

    // Imported tags occupy the low slots of the tag index space, so a module
    // that imports one has no defined tags and vice versa — wvmcc never emits
    // both, which keeps the index arithmetic here to nothing.
    if (defining) {
        module_.tags.push_back(typeidx);
        WasmVM::WasmExport ex;
        ex.name = kLongjmpTagName;
        ex.desc = WasmVM::WasmExport::DescType::tag;
        ex.index = 0;
        module_.exports.push_back(ex);
        linkOnlyExports_.push_back(kLongjmpTagName);
        longjmpTagIdx_ = 0;
        longjmpTagDefined_ = true;
    } else {
        WasmVM::WasmImport imp;
        imp.module = "env";
        imp.name = kLongjmpTagName;
        imp.desc = WasmVM::TagType{typeidx};
        module_.imports.push_back(imp);
        longjmpTagIdx_ = 0;
        longjmpTagDefined_ = false;
    }
    return (WasmVM::index_t)longjmpTagIdx_;
}

WasmVM::index_t ModuleCodegen::longjmpTagForThrow() { return ensureLongjmpTag(true); }
WasmVM::index_t ModuleCodegen::longjmpTagForCatch() { return ensureLongjmpTag(false); }

WasmVM::index_t ModuleCodegen::internFuncType(const WasmVM::FuncType& ft) {
    return wvmcc::internFuncType(module_, ft);
}

std::string ModuleCodegen::getFuncName(const wvmcc::parser::DeclaratorPtr& decl) const {
    if (!decl) return "";
    if (!decl->id.name.empty()) return decl->id.name;
    if (decl->inner) return getFuncName(*decl->inner);
    return "";
}

// True iff `params` is the C `(void)` parameter list (single unnamed `void`
// parameter), which the standard treats as zero parameters.
static bool isVoidParamList(const std::vector<wvmcc::parser::Parameter>& params) {
    if (params.size() != 1) return false;
    const auto& p = params[0];
    if (p.declarator) return false; // a named/typed declarator means a real param
    for (const auto& ts : p.specifiers.typeSpecifiers) {
        if (ts.kind == wvmcc::parser::DeclarationSpecifiers::TypeSpecifier::Kind::Simple
            && ts.simple.size() == 1
            && ts.simple[0] == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void) {
            return true;
        }
    }
    return false;
}

// Build the return TypeNode for a function, correctly applying pointer qualifiers from
// the declarator chain that appear before the function-kind declarator.
static wvmcc::parser::TypeNodePtr buildReturnTypeNode(
    const wvmcc::parser::DeclarationSpecifiers& specs,
    const wvmcc::parser::DeclaratorPtr& decl,
    const wvmcc::parser::Semantic& semantic) {
    // Semantic builds the whole declarator and hands back the Function
    // layer's element, so the return type keeps every layer that decorates
    // it: `int (*g(void))[3]` returns a pointer to an array, `int (*h(void))(int)`
    // a pointer to a function. This used to re-walk the chain here and keep
    // only the Pointer layers, so both came out as `int *`: `*g()` loaded an
    // int where the array's address belonged, `g() + 1` advanced by 4 bytes
    // instead of 12, and `h()(2)` had no callee type at all (#141).
    // canonicalTypeRepr also resolves a typedef-named base type (e.g.
    // `ssize_t` -> long -> i64) so the signature matches the body's view.
    if (auto ret = semantic.functionReturnType(specs, decl)) return ret;
    // Not a function declarator (a typedef'd function type that did not
    // resolve, say): fall back to the bare specifier type.
    return semantic.canonicalTypeRepr(specs, nullptr);
}

WasmVM::FuncType ModuleCodegen::buildFuncTypeFromDef(const wvmcc::parser::FunctionDefPtr& funcDef) const {
    WasmVM::FuncType ft;

    // Hosted-environment override: main() always has the canonical Wasm
    // signature regardless of how its parameter list is spelled in C.
    //   main()              -> () -> i32
    //   main(int, char**)   -> (i32, i64) -> i32
    if (funcDef && getFuncName(funcDef->declarator) == "main") {
        ft.results.push_back(WasmVM::ValueType::i32);
        if (funcDef->params.size() == 2) {
            ft.params = {WasmVM::ValueType::i32, WasmVM::ValueType::i64};
        }
        return ft;
    }

    auto retType = buildReturnTypeNode(funcDef->specifiers, funcDef->declarator, semantic_);
    bool isVoid = retType && retType->kind == wvmcc::parser::TypeNode::Kind::Builtin
                  && !retType->simple.empty()
                  && retType->simple[0] == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
    bool isStructRet = retType && (retType->kind == wvmcc::parser::TypeNode::Kind::Struct
                                   || retType->kind == wvmcc::parser::TypeNode::Kind::Union);

    if (isStructRet) {
        ft.params.push_back(WasmVM::ValueType::i64); // hidden sret pointer
    } else if (!isVoid) {
        ft.results.push_back(retType ? typeMap_.toWasmType(retType) : WasmVM::ValueType::i32);
    }

    if (!isVoidParamList(funcDef->params)) {
        for (const auto& param : funcDef->params) {
            auto paramType = semantic_.canonicalTypeRepr(param.specifiers, param.declarator);
            if (!paramType) {
                ft.params.push_back(WasmVM::ValueType::i32);
            } else if (paramType->kind == wvmcc::parser::TypeNode::Kind::Struct
                       || paramType->kind == wvmcc::parser::TypeNode::Kind::Union) {
                ft.params.push_back(WasmVM::ValueType::i64); // pointer to caller's struct copy
            } else {
                ft.params.push_back(typeMap_.toWasmType(paramType));
            }
        }
    }

    if (funcDef->isVariadic) {
        ft.params.push_back(WasmVM::ValueType::i64); // hidden trailing va_args spill-base pointer
    }

    return ft;
}

WasmVM::FuncType ModuleCodegen::buildFuncTypeFromDecl(const wvmcc::parser::DeclarationPtr& decl) const {
    WasmVM::FuncType ft;

    auto retType = buildReturnTypeNode(decl->specifiers, decl->declarator, semantic_);
    bool isVoid = retType && retType->kind == wvmcc::parser::TypeNode::Kind::Builtin
                  && !retType->simple.empty()
                  && retType->simple[0] == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
    bool isStructRet = retType && (retType->kind == wvmcc::parser::TypeNode::Kind::Struct
                                   || retType->kind == wvmcc::parser::TypeNode::Kind::Union);

    if (isStructRet) {
        ft.params.push_back(WasmVM::ValueType::i64);
    } else if (!isVoid) {
        ft.results.push_back(retType ? typeMap_.toWasmType(retType) : WasmVM::ValueType::i32);
    }

    if (decl->declarator && decl->declarator->kind == wvmcc::parser::Declarator::Kind::Function) {
        const auto& params = decl->declarator->function.params;
        if (!isVoidParamList(params)) {
            for (const auto& param : params) {
                auto paramType = semantic_.canonicalTypeRepr(param.specifiers, param.declarator);
                if (!paramType) {
                    ft.params.push_back(WasmVM::ValueType::i32);
                } else if (paramType->kind == wvmcc::parser::TypeNode::Kind::Struct
                           || paramType->kind == wvmcc::parser::TypeNode::Kind::Union) {
                    ft.params.push_back(WasmVM::ValueType::i64);
                } else {
                    ft.params.push_back(typeMap_.toWasmType(paramType));
                }
            }
        }
        if (decl->declarator->function.isVariadic) {
            ft.params.push_back(WasmVM::ValueType::i64);
        }
    }

    return ft;
}

// ---------------------------------------------------------------------------
// First pass: register types and function symbols, add imports
// ---------------------------------------------------------------------------

void ModuleCodegen::firstPass(const wvmcc::parser::TranslationUnitPtr& tu) {
    if (!tu) return;
    // Pre-scan: collect names of functions DEFINED in this TU. A bare
    // prototype for a name that's defined later in the same TU must not
    // become an import — otherwise the resulting module both imports and
    // exports the function under the same name, which the linker (and
    // any sensible reader) chokes on.
    std::unordered_set<std::string> definedInTU;
    for (const auto& external : tu->externals) {
        if (!external) continue;
        if (auto fd = std::get_if<wvmcc::parser::FunctionDefPtr>(&external->decl)) {
            if (*fd) definedInTU.insert(getFuncName((*fd)->declarator));
        }
    }
    // Wasm requires every imported function to occupy a lower index than any
    // defined function. A function declaration that isn't defined in this TU
    // becomes an import — and such a declaration may appear *after* defined
    // functions in source (e.g. a `sys_*` host import declared mid-file). So
    // register imports in a first pass and definitions in a second, rather than
    // in source order; otherwise a late import is numbered after the defined
    // functions, the emitted import-first layout disagrees, and every `call`
    // index is off (a validation error).
    auto isImportDecl = [&](const wvmcc::parser::ExternalDeclPtr& ext) -> bool {
        auto d = std::get_if<wvmcc::parser::DeclarationPtr>(&ext->decl);
        return d && *d && (*d)->declarator
            && (*d)->declarator->kind == wvmcc::parser::Declarator::Kind::Function
            && !definedInTU.count(getFuncName((*d)->declarator));
    };
    // #300: a linkable TU that defines a function imports the shadow-stack
    // grow helper, which the linker synthesizes; it is a function import, so
    // it is registered with the others, before any definition.
    if (compileMode_ == CompileMode::Linkable && !definedInTU.empty()) {
        WasmVM::FuncType ft;
        ft.params = {WasmVM::ValueType::i64};
        WasmVM::WasmImport imp;
        imp.module = "env";
        imp.name = startwrapper::kStackGrowName;
        imp.desc = internFuncType(ft);
        module_.imports.push_back(imp);
        stackGrowFuncIdx_ = (int)nextFuncIndex_++;
    }
    // Pass 1: imported function declarations (low, contiguous indices).
    for (const auto& external : tu->externals) {
        if (!external) continue;
        if (isImportDecl(external)) registerExternalDecl(external);
    }
    // Pass 2: everything else (definitions; non-function declarations are
    // handled by registerGlobalVars below). Defined-in-TU prototypes are skipped.
    for (const auto& external : tu->externals) {
        if (!external) continue;
        if (isImportDecl(external)) continue;   // already registered in pass 1
        if (auto d = std::get_if<wvmcc::parser::DeclarationPtr>(&external->decl)) {
            if (*d && (*d)->declarator
                && (*d)->declarator->kind == wvmcc::parser::Declarator::Kind::Function
                && definedInTU.count(getFuncName((*d)->declarator))) {
                continue;
            }
        }
        registerExternalDecl(external);
    }

    // #77: register runtime globals + file-scope variable definitions as
    // symbols so function bodies (emitted in secondPass) can resolve them.
    registerGlobalVars(tu);

    // #300: a freestanding module defines the shadow-stack grow helper itself,
    // as the function after every definition (its body is appended once
    // secondPass has emitted theirs).
    if (compileMode_ == CompileMode::Freestanding) {
        stackGrowFuncIdx_ = (int)nextFuncIndex_++;
    }
}

void ModuleCodegen::registerExternalDecl(const wvmcc::parser::ExternalDeclPtr& decl) {
    if (!decl) return;
    std::visit([this](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, wvmcc::parser::FunctionDefPtr>) {
            registerFunctionDef(item);
        } else if constexpr (std::is_same_v<T, wvmcc::parser::DeclarationPtr>) {
            if (item && item->declarator
                && item->declarator->kind == wvmcc::parser::Declarator::Kind::Function) {
                registerFunctionDeclaration(item);
            }
        }
    }, decl->decl);
}

// A function is no-return if it carries the C11 `_Noreturn` function specifier
// or GNU `__attribute__((noreturn))`. Call sites use this to emit a trailing
// `unreachable`, so a non-void caller that ends in e.g. `exit(...)` doesn't
// fall through to its `end` with an empty operand stack (a validation error).
static bool isNoReturn(const wvmcc::parser::DeclarationSpecifiers& specs,
                       const std::vector<wvmcc::parser::GnuAttribute>& attrs) {
    if (specs.hasFuncSpec(wvmcc::parser::FunctionSpecifier::NoReturn)) return true;
    for (const auto& a : attrs) {
        if (a.name == "noreturn" || a.name == "__noreturn__") return true;
    }
    return false;
}

// One C type in the grammar of the `wvmcc.signatures` section
// (docs/object-format.md). Only what a binding generator can act on gets its
// own spelling; anything else is `?`, so the generator can refuse it by name
// rather than guess.
static std::string signatureTypeOf(const wvmcc::parser::TypeNodePtr& type, const TypeMap& typeMap,
                                   const wvmcc::parser::Semantic& semantic);

static std::string signatureOf(const wvmcc::parser::TypeNodePtr& returnType,
                               const std::vector<wvmcc::parser::TypeNodePtr>& params,
                               bool isVariadic, const TypeMap& typeMap,
                               const wvmcc::parser::Semantic& semantic) {
    std::string out = signatureTypeOf(returnType, typeMap, semantic) + "(";
    for (size_t i = 0; i < params.size(); ++i) {
        if (i) out += ",";
        out += signatureTypeOf(params[i], typeMap, semantic);
    }
    if (isVariadic) out += params.empty() ? "..." : ",...";
    return out + ")";
}

static const wvmcc::parser::TypeNodePtr& unqualified(const wvmcc::parser::TypeNodePtr& type) {
    const wvmcc::parser::TypeNodePtr* t = &type;
    while (*t && (*t)->kind == wvmcc::parser::TypeNode::Kind::Qualified && (*t)->pointee) {
        t = &(*t)->pointee;
    }
    return *t;
}

// The type a node names, past qualifiers and typedef-names. The declaration's
// own parameter and return types arrive resolved (canonicalTypeRepr), but the
// types inside a function type -- a callback's parameters and result -- keep
// the typedef-names as written (a Builtin with only `text`), so they are
// resolved here, at every depth.
static wvmcc::parser::TypeNodePtr resolvedType(const wvmcc::parser::TypeNodePtr& type,
                                                const wvmcc::parser::Semantic& semantic) {
    wvmcc::parser::TypeNodePtr t = unqualified(type);
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Builtin && t->simple.empty() && !t->text.empty()) {
        wvmcc::parser::TypeNodePtr next = unqualified(semantic.resolveTypeNameTypedefs(t));
        if (next == t) break; // not a typedef-name
        t = next;
    }
    return t;
}

static std::string signatureTypeOf(const wvmcc::parser::TypeNodePtr& type, const TypeMap& typeMap,
                                   const wvmcc::parser::Semantic& semantic) {
    using Kind = wvmcc::parser::TypeNode::Kind;
    using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
    const auto t = resolvedType(type, semantic);
    if (!t) return "?";
    switch (t->kind) {
    case Kind::Builtin: {
        if (t->simple.empty()) return "?";
        for (auto s : t->simple) {
            if (s == STS::Void) return "v";
            if (s == STS::Bool) return "b";
            if (s == STS::Complex || s == STS::Imaginary) return "?";
            if (s == STS::Double) return "f64";
            if (s == STS::Float) return "f32";
        }
        const size_t bits = typeMap.byteSize(t) * 8;
        if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return "?";
        return std::string(typeMap.isUnsignedScalarInteger(t) ? "u" : "i") + std::to_string(bits);
    }
    case Kind::Enum:
        return "i32";
    case Kind::Pointer:
    case Kind::Array: {
        const auto target = resolvedType(t->kind == Kind::Pointer ? t->pointee : t->element, semantic);
        if (target && target->kind == Kind::Function) {
            return "F" + signatureOf(target->element, target->params, target->isVariadic, typeMap, semantic);
        }
        if (target && target->kind == Kind::Builtin && typeMap.byteSize(target) == 1) {
            for (auto s : target->simple) {
                if (s == STS::Char) return "s";
            }
        }
        return "p";
    }
    case Kind::Function:
        return "F" + signatureOf(t->element, t->params, t->isVariadic, typeMap, semantic);
    case Kind::Struct:
    case Kind::Union:
    case Kind::Qualified:
        return "?";
    }
    return "?";
}

void ModuleCodegen::recordSignature(const std::vector<wvmcc::parser::GnuAttribute>& attrs,
                                    wvmcc::link::SignatureRecord::Kind kind,
                                    const std::string& name,
                                    const wvmcc::parser::TypeNodePtr& returnType,
                                    const std::vector<wvmcc::parser::Parameter>& params,
                                    bool isVariadic,
                                    const std::optional<wvmcc::SourceSpan>& span) {
    bool marked = false;
    for (const auto& attr : attrs) {
        if (attr.name == "wvmcc_signature") marked = true;
    }
    if (!marked) return;
    auto error = [&](const std::string& message) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = message;
        if (span) d.span = *span;
        diagnostics_.push_back(std::move(d));
    };

    std::vector<wvmcc::parser::TypeNodePtr> paramTypes;
    if (!isVoidParamList(params)) {
        for (const auto& p : params) {
            paramTypes.push_back(semantic_.canonicalTypeRepr(p.specifiers, p.declarator));
        }
    }
    std::string signature = signatureOf(returnType, paramTypes, isVariadic, typeMap_, semantic_);

    // A buffer is a pointer and a length, named the way GCC's
    // access(mode, ref-index, size-index) names them: 1-based parameter
    // positions. The mode is not recorded -- a binding copies the bytes in
    // either case.
    for (const auto& attr : attrs) {
        if (attr.name != "access") continue;
        if (attr.intArgs.size() != 2) {
            error("'" + name + "': wvmcc_signature reads access(mode, ref-index, size-index) "
                  "with both indices");
            return;
        }
        const long long ref = attr.intArgs[0], size = attr.intArgs[1];
        const long long count = (long long)paramTypes.size();
        if (ref < 1 || ref > count || size < 1 || size > count || ref == size) {
            error("'" + name + "': access(" + std::to_string(ref) + ", " + std::to_string(size) +
                  ") does not name two parameters of its " + std::to_string(count));
            return;
        }
        const std::string refType = signatureTypeOf(paramTypes[(size_t)ref - 1], typeMap_, semantic_);
        const std::string sizeType = signatureTypeOf(paramTypes[(size_t)size - 1], typeMap_, semantic_);
        if ((refType != "p" && refType != "s") || sizeType.empty() ||
            (sizeType[0] != 'i' && sizeType[0] != 'u')) {
            error("'" + name + "': access(" + std::to_string(ref) + ", " + std::to_string(size) +
                  ") needs a data pointer and an integer length");
            return;
        }
        signature += "@" + std::to_string(ref) + ":" + std::to_string(size);
    }
    signatures_.push_back({kind, name, std::move(signature)});
}

void ModuleCodegen::registerFunctionDef(const wvmcc::parser::FunctionDefPtr& funcDef) {
    if (!funcDef) return;

    auto ft = buildFuncTypeFromDef(funcDef);
    WasmVM::index_t typeidx = internFuncType(ft);

    std::string name = getFuncName(funcDef->declarator);
    funcTypeIdx_[name] = typeidx;

    FuncSymbol sym;
    sym.type = buildReturnTypeNode(funcDef->specifiers, funcDef->declarator, semantic_);
    sym.funcIndex = nextFuncIndex_++;
    sym.isImport = false;
    sym.isVariadic = funcDef->isVariadic;
    sym.noReturn = isNoReturn(funcDef->specifiers, funcDef->gnuAttributes);
    sym.namedParamCount = isVoidParamList(funcDef->params)
                              ? 0
                              : static_cast<int>(funcDef->params.size());
    if (!isVoidParamList(funcDef->params)) {
        for (const auto& p : funcDef->params) {
            auto pt = semantic_.canonicalTypeRepr(p.specifiers, p.declarator);
            sym.paramTypes.push_back(
                pt ? typeMap_.toWasmType(pt) : WasmVM::ValueType::i32);
            sym.paramTypeNodes.push_back(pt);
        }
    }
    symbolTable_.defineFunction(name, sym);

    if (name == "main") {
        mainFuncIndex_ = sym.funcIndex;
        // M2-L6: linkable-mode TUs export `main` as a hint to the linker,
        // which uses it to wire the crt0 start function. Freestanding mode
        // exports main via the start wrapper instead.
        if (compileMode_ == CompileMode::Linkable) {
            WasmVM::WasmExport ex;
            ex.name = "main";
            ex.desc = WasmVM::WasmExport::DescType::func;
            ex.index = (WasmVM::index_t)sym.funcIndex;
            module_.exports.push_back(ex);
        }
    }

    // M2-C: explicit export opt-in via GNU attributes. `static` functions
    // are always internal (C standard); for other functions, exports are
    // additive — neither this nor `main`'s start-wrapper export conflict.
    const bool isStatic = funcDef->specifiers.hasStorage(
        wvmcc::parser::StorageClass::Static);
    if (!isStatic) {
        std::optional<std::string> exportName;
        for (const auto& attr : funcDef->gnuAttributes) {
            if (attr.name == "export_name" && !attr.stringArgs.empty()) {
                exportName = attr.stringArgs[0];
            } else if (attr.name == "visibility" && !attr.stringArgs.empty()
                       && attr.stringArgs[0] == "default") {
                if (!exportName) exportName = name;
            }
        }
        // M2-L*: linkable mode auto-exports every non-static function so the
        // linker's name-based resolver can wire cross-TU calls. Without this,
        // the only externally-visible names would be those tagged with
        // export_name/visibility attributes — which is fine for freestanding
        // but useless when this object is destined for libc.a.
        if (!exportName && compileMode_ == CompileMode::Linkable && name != "main") {
            exportName = name;
            linkOnlyExports_.push_back(name);
        }
        if (exportName) {
            WasmVM::WasmExport ex;
            ex.name = *exportName;
            ex.desc = WasmVM::WasmExport::DescType::func;
            ex.index = (WasmVM::index_t)sym.funcIndex;
            module_.exports.push_back(ex);
        }
    }

    // A described definition is described by the name it is
    // exported under, which only an explicit export gives it -- the linkable
    // auto-export is dropped at link.
    bool described = false;
    for (const auto& attr : funcDef->gnuAttributes) {
        if (attr.name == "wvmcc_signature") described = true;
    }
    if (described) {
        std::optional<std::string> interfaceName;
        if (!isStatic) {
            for (const auto& attr : funcDef->gnuAttributes) {
                if (attr.name == "export_name" && !attr.stringArgs.empty()) {
                    interfaceName = attr.stringArgs[0];
                } else if (attr.name == "visibility" && !attr.stringArgs.empty() &&
                           attr.stringArgs[0] == "default" && !interfaceName) {
                    interfaceName = name;
                }
            }
        }
        if (!interfaceName) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "'" + name + "': wvmcc_signature on a definition needs export_name or "
                        "visibility(\"default\") -- the signature is described by its export name";
            d.span = funcDef->span;
            diagnostics_.push_back(std::move(d));
        } else {
            recordSignature(funcDef->gnuAttributes, wvmcc::link::SignatureRecord::Exported,
                            *interfaceName, sym.type, funcDef->params, funcDef->isVariadic,
                            funcDef->span);
        }
    }
}

void ModuleCodegen::registerFunctionDeclaration(const wvmcc::parser::DeclarationPtr& decl) {
    if (!decl || !decl->declarator) return;

    // A name with internal linkage must never become an import: an import is
    // external visibility, exactly what `static` denies. Only an *undefined*
    // static declaration reaches here — one with a definition is filtered out
    // by definedInTU — so this is a declaration with nothing behind it.
    // Evaluated uses are already a 6.9p3 error from Semantic; what still has
    // to work is an unevaluated one (`sizeof(&f)`), which needs the type but
    // never the index. So the symbol is registered with its real signature and
    // funcIndex -1, and no import entry is emitted.
    const bool internalLinkage =
        decl->specifiers.hasStorage(wvmcc::parser::StorageClass::Static);

    auto ft = buildFuncTypeFromDecl(decl);
    WasmVM::index_t typeidx = internFuncType(ft);

    std::string name = getFuncName(decl->declarator);
    funcTypeIdx_[name] = typeidx;

    std::string importModule = "env";
    std::string importName = name;
    for (const auto& attr : decl->gnuAttributes) {
        if (attr.name == "import_module" && !attr.stringArgs.empty()) {
            importModule = attr.stringArgs[0];
        } else if (attr.name == "import_name" && !attr.stringArgs.empty()) {
            importName = attr.stringArgs[0];
        }
    }

    if (!internalLinkage) {
        WasmVM::WasmImport imp;
        imp.module = importModule;
        imp.name = importName;
        imp.desc = typeidx;
        module_.imports.push_back(imp);
    }

    FuncSymbol sym;
    // Carry the structured return type so call-site type queries
    // (getExprTypeNode for K::Call) see the real `void *`/etc., not the
    // i32 fallback that was used before — that fallback corrupted casts
    // applied to imported-function return values.
    sym.type = buildReturnTypeNode(decl->specifiers, decl->declarator, semantic_);
    // -1 marks "declared, no body and no import" — not callable. Only an
    // internal-linkage declaration gets it, and it must not consume a function
    // index, since indices are the import section's own numbering.
    sym.funcIndex = internalLinkage ? -1 : (int)nextFuncIndex_++;
    sym.isImport = !internalLinkage;
    sym.noReturn = isNoReturn(decl->specifiers, decl->gnuAttributes);
    if (decl->declarator->kind == wvmcc::parser::Declarator::Kind::Function) {
        sym.isVariadic = decl->declarator->function.isVariadic;
        const auto& dparams = decl->declarator->function.params;
        sym.namedParamCount = isVoidParamList(dparams)
                                  ? 0
                                  : static_cast<int>(dparams.size());
        // Wasm value types for each named C parameter — drives call-site
        // argument coercion (i32 → i64, etc.) so we don't trip validation
        // when an `int` literal is passed where the callee expects i64.
        if (!isVoidParamList(dparams)) {
            for (const auto& p : dparams) {
                auto pt = semantic_.canonicalTypeRepr(p.specifiers, p.declarator);
                sym.paramTypes.push_back(
                    pt ? typeMap_.toWasmType(pt) : WasmVM::ValueType::i32);
                sym.paramTypeNodes.push_back(pt);
            }
        }
    }
    symbolTable_.defineFunction(name, sym);

    // A described declaration names a function some other input
    // defines (in a binding generator's case, the code it generates).
    if (decl->declarator->kind == wvmcc::parser::Declarator::Kind::Function) {
        bool described = false;
        for (const auto& attr : decl->gnuAttributes) {
            if (attr.name == "wvmcc_signature") described = true;
        }
        if (described && internalLinkage) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "'" + name + "': wvmcc_signature on a static declaration -- "
                        "nothing outside this file can define it";
            d.span = decl->span;
            diagnostics_.push_back(std::move(d));
        } else {
            recordSignature(decl->gnuAttributes, wvmcc::link::SignatureRecord::Declared, name,
                            sym.type, decl->declarator->function.params,
                            decl->declarator->function.isVariadic, decl->span);
        }
    }
}

// ---------------------------------------------------------------------------
// #79: function-pointer support. Every function whose address is taken (via
// `&f` or a bare-name decay) interns a funcref-table slot during body emission
// (internFuncTableSlot). After secondPass we materialize a funcref table sized
// to those slots plus an active element segment populating table[slot] =
// ref.func(f). call_indirect dispatches through this table; the linker merges
// per-TU tables into one when combining objects.
// ---------------------------------------------------------------------------

void ModuleCodegen::emitFuncTable() {
    // A module that only *calls* through function pointers (e.g. qsort taking a
    // `compar` parameter) takes no function address of its own, so it has no
    // slots — yet its call_indirect still needs table 0 to exist to validate.
    // Detect that case and emit an empty table the linker will later grow.
    if (funcTableSlots_.empty()) {
        bool usesCallIndirect = false;
        for (const auto& f : module_.funcs) {
            for (const auto& instr : f.body) {
                if (instr.opcode == WasmVM::Opcode::Call_indirect) {
                    usesCallIndirect = true;
                    break;
                }
            }
            if (usesCallIndirect) break;
        }
        if (!usesCallIndirect) return;
        WasmVM::TableType t;
        t.limits.min = 0;
        t.limits.max = std::nullopt;
        t.limits.is64 = false;
        t.elemtype = WasmVM::ValueType(WasmVM::ValueType::funcref);
        module_.tables.push_back(t);
        return;
    }

    const size_t nslots = funcTableSlots_.size();

    // Define a local funcref table 0 sized to fit every slot. Objects compiled
    // with -c carry their own table so they validate standalone; the linker
    // concatenates them.
    WasmVM::TableType t;
    t.limits.min = (WasmVM::offset_t)nslots;
    t.limits.max = (WasmVM::offset_t)nslots;
    t.limits.is64 = false;
    t.elemtype = WasmVM::ValueType(WasmVM::ValueType::funcref);
    module_.tables.push_back(t);

    // Active element segment: table[slot] = ref.func(funcIndex). Order the
    // entries by slot so elemlist[i] populates slot i from offset 0.
    std::vector<std::string> bySlot(nslots);
    for (const auto& [name, slot] : funcTableSlots_) bySlot[slot] = name;

    WasmVM::WasmElem elem;
    elem.type = WasmVM::ValueType(WasmVM::ValueType::funcref);
    elem.mode.type = WasmVM::WasmElem::ElemMode::Mode::active;
    elem.mode.tableidx = 0;
    elem.mode.offset = WasmVM::Instr::I32_const{0};
    for (const auto& name : bySlot) {
        auto sym = symbolTable_.lookupFunction(name);
        WasmVM::index_t fidx = sym ? (WasmVM::index_t)sym->funcIndex : 0;
        elem.elemlist.push_back(WasmVM::Instr::Ref_func{fidx});
    }
    module_.elems.push_back(std::move(elem));
}

// ---------------------------------------------------------------------------
// Second pass: generate function bodies
// ---------------------------------------------------------------------------

void ModuleCodegen::secondPass(const wvmcc::parser::TranslationUnitPtr& tu) {
    if (!tu) return;
    for (const auto& external : tu->externals) {
        if (!external) continue;
        std::visit([this](const auto& item) {
            using T = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<T, wvmcc::parser::FunctionDefPtr>) {
                emitFunctionDefinition(item);
            }
        }, external->decl);
    }
    emitStringLiterals();
}

void ModuleCodegen::emitFunctionDefinition(const wvmcc::parser::FunctionDefPtr& funcDef) {
    if (!funcDef) return;

    FunctionCodegen funcCodegen(typeMap_, symbolTable_, &dataAllocator_, this, &semantic_);
    auto wasmFunc = funcCodegen.generate(funcDef, semantic_);

    // Surface any per-function codegen diagnostics (e.g. unimplemented
    // constructs, undeclared identifiers) up to the driver.
    const auto& fcDiags = funcCodegen.getDiagnostics();
    diagnostics_.insert(diagnostics_.end(), fcDiags.begin(), fcDiags.end());

    auto ft = buildFuncTypeFromDef(funcDef);
    wasmFunc.typeidx = internFuncType(ft);

    // M2-E: collect data-pointer sites from this function into module-level
    // relocation records. Each unique data address becomes a data symbol.
    if (compileMode_ == CompileMode::Linkable) {
        size_t codeFuncIdx = module_.funcs.size();
        for (const auto& site : funcCodegen.getDataPtrSites()) {
            // Dedup data symbols by address.
            size_t symIdx = (size_t)-1;
            for (size_t i = 0; i < dataSymbols_.size(); ++i) {
                if (dataSymbols_[i].address == site.address) { symIdx = i; break; }
            }
            if (symIdx == (size_t)-1) {
                symIdx = dataSymbols_.size();
                dataSymbols_.push_back({
                    std::string("$str.") + std::to_string(site.address),
                    site.address,
                });
            }
            relocations_.push_back({codeFuncIdx, site.instrIdx, symIdx, 0});
        }
        // #79: function-pointer sites — i64.const (tag | slot) constants whose
        // embedded slot the linker rebases when merging per-TU funcref tables.
        for (const auto& site : funcCodegen.getFuncPtrSites()) {
            funcPtrRelocs_.push_back({codeFuncIdx, site.instrIdx});
        }
    }

    if (funcCodegen.hasFrame()) {   // optimizations#13
        FrameInfo frame{(uint32_t)funcCodegen.getFramePointerLocal(),
                        (uint64_t)funcCodegen.getFrameSize(), {}};
        for (const auto& o : funcCodegen.getFrameObjects()) frame.objects.push_back({o.offset, o.size});
        frames_[module_.funcs.size()].push_back(std::move(frame));
    }
    codeFuncInfo_[module_.funcs.size()] =
        {getFuncName(funcDef->declarator), funcDef->span};
    localNames_[(WasmVM::index_t)module_.funcs.size()] = funcCodegen.getLocalNames();   // #339
    module_.funcs.push_back(wasmFunc);
}

// LANG-6.6-06: function-pointer tag, mirroring FunctionCodegen::kFuncPtrTag
// (high nibble 0xF marks a tagged funcref-table slot). Kept in sync by value.
static constexpr std::int64_t kModFuncPtrTag = (std::int64_t)0xF << 60;

// #251: the pointer tag of an object placed in memory N (wvmcc_memidx(N),
// N in 2..14), mirroring FunctionCodegen::kMemidxShift: the run-time `&obj`
// ORs it in (emitApplyTag), so an address constant has to carry it too. A
// mem[0] object's tag is 0. The linker only adds to these values (the data
// delta, or the defining object's address for reloc.DATASYM), which leaves
// the high nibble as it is.
static std::int64_t memidxTag(std::uint8_t memidx) {
    return memidx >= 2 ? (std::int64_t)memidx << 60 : 0;
}

// Strip top-level cv-qualifier wrappers to reach the real type shape.
static wvmcc::parser::TypeNodePtr unwrapQual(wvmcc::parser::TypeNodePtr t) {
    using TK = wvmcc::parser::TypeNode::Kind;
    while (t && t->kind == TK::Qualified && t->pointee) t = t->pointee;
    return t;
}

// #288: is `init` a braced string literal, `{ "abc" }`, that initializes the
// character array `t` as the string itself does (6.7.9p14, p15)? Exactly one
// clause, with no designator, that is a string literal, for an array whose
// element is an integer type (not _Bool) of the literal's element size: char
// for "" and u8"", the 2- or 4-byte types for u"", U"" and L"". Semantic
// unbraces such an initializer only for a whole object (#235); here it is a
// member or an element.
static bool isBracedStringForCharArray(const wvmcc::parser::TypeNodePtr& t,
                                       const wvmcc::parser::InitializerPtr& init,
                                       const TypeMap& typeMap) {
    using namespace wvmcc::parser;
    if (!t || t->kind != TypeNode::Kind::Array || !t->element || !init
        || init->kind != Initializer::Kind::List || init->clauses.size() != 1
        || !init->clauses[0].designators.empty())
        return false;
    const auto& c = init->clauses[0].init;
    if (!c || c->kind != Initializer::Kind::Expr || !c->expr || c->expr->kind != Expr::Kind::String)
        return false;
    auto e = unwrapQual(t->element);
    if (!e || e->kind != TypeNode::Kind::Builtin) return false;
    using STS = DeclarationSpecifiers::SimpleTypeSpecifier;
    for (auto s : e->simple)
        if (s == STS::Bool || s == STS::Float || s == STS::Double) return false;
    return typeMap.byteSize(e) == (size_t)static_cast<const StringLiteral&>(*c->expr).elemSize;
}

// LANG-6.6-06: evaluate the address of a designator (the operand of `&`, or an
// array/struct sub-object reached via [], ., *). Returns the mem[0] address and
// the designated type, or a function designator. Nullopt if not a link-time
// constant designator.
std::optional<ModuleCodegen::Designator>
ModuleCodegen::evalDesignator(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    using TK = wvmcc::parser::TypeNode::Kind;
    if (!e) return std::nullopt;

    if (e->kind == K::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*e);
        if (auto fs = symbolTable_.lookupFunction(id.name)) {
            Designator d;
            d.isFunc = true;
            d.funcSlot = internFuncTableSlot(id.name);
            return d;
        }
        if (auto sym = symbolTable_.lookup(id.name)) {
            if (auto* gm = std::get_if<GlobalMem>(&*sym)) {
                if (gm->isImport) {
                    // #220: another TU defines it; its address is filled in
                    // by the linker (reloc.DATASYM), which needs linking.
                    if (compileMode_ != CompileMode::Linkable) return std::nullopt;
                    Designator d;
                    d.addr = memidxTag(gm->memidx); // #251: the addend carries the tag
                    d.type = unwrapQual(gm->type);
                    d.sym = id.name;
                    return d;
                }
                Designator d;
                d.addr = (std::int64_t)gm->address | memidxTag(gm->memidx);
                d.type = unwrapQual(gm->type);
                return d;
            }
        }
        return std::nullopt;
    }

    if (e->kind == K::Member) {
        const auto& m = static_cast<const wvmcc::parser::MemberExpr&>(*e);
        if (m.isArrow) return std::nullopt; // p->m needs a load — not constant
        auto base = evalDesignator(m.base);
        if (!base || base->isFunc || !base->type) return std::nullopt;
        auto st = unwrapQual(base->type);
        if (!st || (st->kind != TK::Struct && st->kind != TK::Union))
            return std::nullopt;
        auto fieldType = typeMap_.getFieldType(st, m.member);
        if (!fieldType) return std::nullopt;
        Designator d;
        d.addr = base->addr + (std::int64_t)typeMap_.getFieldOffset(st, m.member);
        d.type = unwrapQual(fieldType);
        d.sym = base->sym;
        return d;
    }

    if (e->kind == K::Index) {
        const auto& ix = static_cast<const wvmcc::parser::IndexExpr&>(*e);
        // One operand designates an array (or address-constant pointer), the
        // other is an integer constant.
        // #170: the array operand's designator is kept, not evaluated again —
        // a compound-literal operand would be materialized a second time.
        const wvmcc::parser::ExprPtr* idxE = nullptr;
        std::optional<Designator> arr;
        auto baseDes = evalDesignator(ix.base);
        if (baseDes && baseDes->type && unwrapQual(baseDes->type)->kind == TK::Array) {
            arr = baseDes; idxE = &ix.index;
        } else {
            auto idxDes = evalDesignator(ix.index);
            if (idxDes && idxDes->type && unwrapQual(idxDes->type)->kind == TK::Array) {
                arr = idxDes; idxE = &ix.base;         // commuted: k[arr]
            }
        }
        if (arr) {
            auto at = unwrapQual(arr->type);
            auto elem = at->element ? unwrapQual(at->element) : nullptr;
            if (!elem) return std::nullopt;
            auto k = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(*idxE);
            if (!k) return std::nullopt;
            Designator d;
            d.addr = arr->addr + (std::int64_t)(*k) * (std::int64_t)typeMap_.byteSize(elem);
            d.type = elem;
            d.sym = arr->sym;
            return d;
        }
        // Indexing an address-constant pointer value: `(arr + 1)[2]`, `p[2]`
        // where p decays from an address constant.
        if (auto ac = evalAddressConstInit(ix.base);
            ac && !ac->isFuncPtr && ac->pointee) {
            auto k = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(ix.index);
            if (!k) return std::nullopt;
            Designator d;
            d.addr = ac->value + (std::int64_t)(*k) * (std::int64_t)typeMap_.byteSize(ac->pointee);
            d.type = ac->pointee;
            d.sym = ac->sym;
            return d;
        }
        return std::nullopt;
    }

    if (e->kind == K::Unary) {
        const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*e);
        if (u.op == "*") {
            // *P designates the object P points at.
            if (auto ac = evalAddressConstInit(u.rhs);
                ac && !ac->isFuncPtr && ac->pointee) {
                Designator d;
                d.addr = ac->value;
                d.type = ac->pointee;
                d.sym = ac->sym;
                return d;
            }
        }
        return std::nullopt;
    }

    // #170: a file-scope compound literal is an object of static storage
    // duration (6.5.2.5p5), so it designates a link-time address like a named
    // static: `&(struct P){…}`, and sub-objects of it via `.` / `[k]`.
    if (e->kind == K::CompoundLiteral) {
        const auto& cl = static_cast<const wvmcc::parser::CompoundLiteral&>(*e);
        auto addr = materializeCompoundLiteral(cl);
        if (!addr) return std::nullopt;
        Designator d;
        d.addr = (std::int64_t)*addr;
        d.type = unwrapQual(cl.type);
        return d;
    }

    return std::nullopt;
}

// LANG-6.6-06: evaluate a pointer-valued address constant (6.6p9).
std::optional<ModuleCodegen::AddrConst>
ModuleCodegen::evalAddressConstInit(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    using TK = wvmcc::parser::TypeNode::Kind;
    if (!e) return std::nullopt;

    // A pointer cast preserves the address value (LP64: all pointers are i64).
    if (e->kind == K::Cast) {
        const auto& c = static_cast<const wvmcc::parser::CastExpr&>(*e);
        auto ac = evalAddressConstInit(c.expr);
        // #250: after `(T *)`, pointer arithmetic is in units of T (6.5.6p8),
        // so `(char *)arr + 4` moves 4 bytes. A cast to void * keeps the
        // operand's pointee (arithmetic on void * is not C, 6.5.6p2). A cast
        // to a typedef name arrives here resolved by Semantic (#253).
        auto ct = unwrapQual(c.type);
        if (ac && ct && ct->kind == TK::Pointer && ct->pointee) {
            auto pt = unwrapQual(ct->pointee);
            using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
            bool isVoid = pt && pt->kind == TK::Builtin && pt->simple.size() == 1
                && pt->simple[0] == STS::Void;
            if (pt && !isVoid) ac->pointee = pt;
        }
        return ac;
    }

    if (e->kind == K::Unary) {
        const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*e);
        if (u.op == "&") {
            auto d = evalDesignator(u.rhs);
            if (!d) return std::nullopt;
            AddrConst ac;
            if (d->isFunc) {
                ac.value = kModFuncPtrTag | (std::int64_t)d->funcSlot;
                ac.isFuncPtr = true;
            } else {
                ac.value = d->addr;
                ac.pointee = d->type;
                ac.sym = d->sym;
            }
            return ac;
        }
        if (u.op == "+") return evalAddressConstInit(u.rhs);
        return std::nullopt;
    }

    if (e->kind == K::Ident) {
        const auto& id = static_cast<const wvmcc::parser::IdentifierExpr&>(*e);
        if (auto fs = symbolTable_.lookupFunction(id.name)) {
            AddrConst ac;
            ac.value = kModFuncPtrTag | (std::int64_t)internFuncTableSlot(id.name);
            ac.isFuncPtr = true;
            return ac;
        }
        if (auto sym = symbolTable_.lookup(id.name)) {
            if (auto* gm = std::get_if<GlobalMem>(&*sym)) {
                // #220: an array another TU defines decays to its address,
                // filled in by the linker.
                if (gm->isImport && compileMode_ != CompileMode::Linkable)
                    return std::nullopt;
                auto t = unwrapQual(gm->type);
                if (t && t->kind == TK::Array) {       // array-to-pointer decay
                    AddrConst ac;
                    if (gm->isImport) ac.sym = id.name;
                    else ac.value = (std::int64_t)gm->address;
                    ac.value |= memidxTag(gm->memidx); // #251
                    ac.pointee = t->element ? unwrapQual(t->element) : nullptr;
                    return ac;
                }
            }
        }
        return std::nullopt;
    }

    // #161: a string literal is an array of static storage duration (6.4.5p6)
    // that decays to a pointer to its first char — an address constant.
    // Intern it like a string literal in a function body, so the same
    // literal shares one copy and emitStringLiterals writes its bytes; the
    // site is relocated with the rest of this TU's mem[0] data. Without this
    // case the pointer was left zero and the literal never emitted.
    if (e->kind == K::String) {
        const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(*e);
        AddrConst ac;
        // #168: a wide literal's terminator is one element of zeros; the
        // allocator appends one zero byte, so add the rest.
        ac.value = (std::int64_t)dataAllocator_.internString(
            sl.value + std::string((size_t)sl.elemSize - 1, '\0'));
        auto ch = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        ch->kind = TK::Builtin;
        ch->simple = wvmcc::parser::literalElementSpecs(sl.prefix);
        ac.pointee = ch;
        return ac;
    }

    // A file-scope compound literal (6.5.2.5p5: static storage duration). Bake
    // its object into a data segment and use that object's address — for an
    // array literal this is the array-to-pointer decay (`int *p = (int[]){…}`).
    if (e->kind == K::CompoundLiteral) {
        const auto& cl = static_cast<const wvmcc::parser::CompoundLiteral&>(*e);
        auto addr = materializeCompoundLiteral(cl);
        if (!addr) return std::nullopt;
        AddrConst ac;
        ac.value = (std::int64_t)*addr;
        auto t = unwrapQual(cl.type);
        ac.pointee = (t && t->kind == TK::Array)
                         ? (t->element ? unwrapQual(t->element) : nullptr)
                         : t;
        return ac;
    }

    // Pointer ± integer constant (array decay base or another address const).
    if (e->kind == K::Binary) {
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*e);
        if (b.op != "+" && b.op != "-") return std::nullopt;
        // Identify the pointer operand and the integer operand.
        auto lp = evalAddressConstInit(b.lhs);
        if (lp && !lp->isFuncPtr && lp->pointee) {
            auto k = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(b.rhs);
            if (!k) return std::nullopt;
            std::int64_t scaled = (std::int64_t)(*k) * (std::int64_t)typeMap_.byteSize(lp->pointee);
            AddrConst ac = *lp;
            ac.value = lp->value + (b.op == "+" ? scaled : -scaled);
            return ac;
        }
        if (b.op == "+") { // n + ptr
            auto rp = evalAddressConstInit(b.rhs);
            if (rp && !rp->isFuncPtr && rp->pointee) {
                auto k = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(b.lhs);
                if (!k) return std::nullopt;
                AddrConst ac = *rp;
                ac.value = rp->value + (std::int64_t)(*k) * (std::int64_t)typeMap_.byteSize(rp->pointee);
                return ac;
            }
        }
        return std::nullopt;
    }

    return std::nullopt;
}

std::optional<size_t>
ModuleCodegen::materializeCompoundLiteral(const wvmcc::parser::CompoundLiteral& cl) {
    using TK = wvmcc::parser::TypeNode::Kind;
    auto type = cl.type;
    if (!type || !cl.init) return std::nullopt;

    // Complete an unknown-size array literal from its initializer (6.7.9p22):
    // largest designated index + 1, else the clause count.
    if (type->kind == TK::Array && !type->sizeExpr.has_value()
        && cl.init->kind == wvmcc::parser::Initializer::Kind::List) {
        long long cursor = 0, maxLen = 0;
        for (const auto& c : cl.init->clauses) {
            if (!c.designators.empty()
                && c.designators.front().kind == wvmcc::parser::Designator::Kind::Index
                && c.designators.front().index) {
                auto vi = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(
                    c.designators.front().index.value());
                if (vi.has_value()) cursor = *vi;
            }
            cursor += 1;
            if (cursor > maxLen) maxLen = cursor;
        }
        auto il = std::make_shared<wvmcc::parser::IntegerLiteral>();
        il->kind = wvmcc::parser::Expr::Kind::Integer;
        il->value = maxLen;
        il->raw = std::to_string(maxLen);
        type->sizeExpr = il;
    }

    size_t size = typeMap_.byteSize(type);
    size_t align = typeMap_.byteAlignment(type);
    if (size == 0) return std::nullopt;
    size_t addr = allocateStaticStorage(size, align);

    // Encode the literal's bytes into its own segment. Any nested address sites
    // belong to THIS object's segment, so isolate pendingAddrSites_ around the
    // encode (the caller's outer encode is mid-flight and owns its own sites).
    std::vector<std::byte> bytes(size, std::byte{0});
    auto savedPending = std::move(pendingAddrSites_);
    pendingAddrSites_.clear();
    bool ok = encodeConstInit(type, cl.init, 0, bytes);
    auto literalSites = std::move(pendingAddrSites_);
    pendingAddrSites_ = std::move(savedPending);
    if (!ok) return std::nullopt;

    WasmVM::WasmData seg;
    seg.mode.type = WasmVM::WasmData::DataMode::Mode::active;
    seg.mode.memidx = 0;
    seg.mode.offset = WasmVM::Instr::I64_const{(WasmVM::i64_t)addr};
    seg.init = std::move(bytes);
    size_t dataIdx = module_.datas.size();
    module_.datas.push_back(std::move(seg));
    drainPendingAddrSites(dataIdx, literalSites);
    return addr;
}

// #77: encode a constant scalar initializer expression into `out` (little-
// endian, `size` bytes). Returns false if the initializer is not a simple
// compile-time constant we can encode (caller then leaves storage zeroed).
static bool encodeScalarConstInit(const wvmcc::parser::ExprPtr& expr,
                                  size_t size, bool isFloat,
                                  std::vector<std::byte>& out) {
    using K = wvmcc::parser::Expr::Kind;
    if (!expr) return false;
    // Peel a leading unary minus on a numeric literal.
    if (isFloat) {
        double dv = 0.0;
        bool neg = false;
        const wvmcc::parser::Expr* e = expr.get();
        if (e->kind == K::Unary) {
            const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*e);
            if (u.op == "-") { neg = true; e = u.rhs.get(); }
            else if (u.op == "+") { e = u.rhs.get(); }
        }
        if (e && e->kind == K::Float)
            dv = static_cast<const wvmcc::parser::FloatLiteral&>(*e).value;
        else if (e && e->kind == K::Integer)
            dv = (double)static_cast<const wvmcc::parser::IntegerLiteral&>(*e).value;
        else return false;
        if (neg) dv = -dv;
        if (size == 4) { float f = (float)dv; std::memcpy(out.data(), &f, 4); }
        else           { std::memcpy(out.data(), &dv, 8); }
        return true;
    }
    // Fold any integer constant expression (literals, unary +/-, |, <<, &,
    // arithmetic, enum constants, …) — e.g. `_F_WRITE | _F_LINEBUF`.
    auto folded = wvmcc::parser::ConstExprEvaluator::foldIntegerArithmeticConstant(expr);
    if (!folded) return false;
    auto uv = (std::uint64_t)(std::int64_t)*folded;
    for (size_t i = 0; i < size && i < 8; ++i)
        out[i] = std::byte((uv >> (8 * i)) & 0xFF);
    return true;
}

// #208: write a constant into a bit-field's bits only, leaving the rest of
// its storage unit (other bit-fields) as it is. `init` is the member's
// initializer, an expression or a one-clause braced list (6.7.9p11). The
// value is converted as by assignment: to 0/1 for _Bool, otherwise its low
// `bitWidth` bits (6.7.2.1p10, 6.3.1.3).
static bool encodeBitfieldConstInit(const wvmcc::parser::TypeNodePtr& fieldType,
                                    const wvmcc::parser::InitializerPtr& init,
                                    const BitFieldInfo& bi, size_t unitOff,
                                    std::vector<std::byte>& out) {
    using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
    auto in = init;
    while (in && in->kind == wvmcc::parser::Initializer::Kind::List) {
        if (in->clauses.empty()) return false;
        in = in->clauses.front().init;
    }
    if (!in || !in->expr) return false;
    auto v = wvmcc::parser::ConstExprEvaluator::foldIntegerArithmeticConstant(in->expr);
    if (!v) return false;
    std::uint64_t uv = (std::uint64_t)(std::int64_t)*v;
    auto t = fieldType;
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified) t = t->pointee;
    if (t && t->kind == wvmcc::parser::TypeNode::Kind::Builtin)
        for (auto s : t->simple) if (s == STS::Bool) uv = (uv != 0);
    const size_t unit = bi.storageSize;
    if (unit == 0 || unit > 8 || unitOff + unit > out.size()) return false;
    const std::uint64_t mask = bi.bitWidth >= 64 ? ~0ull : ((1ull << bi.bitWidth) - 1);
    std::uint64_t word = 0;
    for (size_t i = 0; i < unit; ++i)
        word |= (std::uint64_t)std::to_integer<unsigned>(out[unitOff + i]) << (8 * i);
    word = (word & ~(mask << bi.bitOffset)) | ((uv & mask) << bi.bitOffset);
    for (size_t i = 0; i < unit; ++i)
        out[unitOff + i] = std::byte((word >> (8 * i)) & 0xFF);
    return true;
}

// #228: reduce an integer to the width and signedness of its type
// (6.3.1.3: modulo 2^N for an unsigned type; wvmcc also wraps a signed one,
// as the generated code does).
static std::int64_t fitInteger(std::int64_t v, unsigned bits, bool uns) {
    switch (bits) {
        case 8:  return uns ? (std::int64_t)(std::uint8_t)v  : (std::int64_t)(std::int8_t)v;
        case 16: return uns ? (std::int64_t)(std::uint16_t)v : (std::int64_t)(std::int16_t)v;
        case 32: return uns ? (std::int64_t)(std::uint32_t)v : (std::int64_t)(std::int32_t)v;
        default: return v;
    }
}

// The integer promotions (6.3.1.1p2): a type narrower than int becomes int.
ModuleCodegen::ArithConst ModuleCodegen::promoteInteger(ArithConst t) {
    if (t.k == ArithConst::K::Int && (t.bits < 32 || t.isBool)) {
        t.bits = 32; t.uns = false; t.isBool = false;
    }
    return t;
}

// The usual arithmetic conversions (6.3.1.8p1) of two promoted types.
ModuleCodegen::ArithConst ModuleCodegen::commonArithType(ArithConst a, ArithConst b) {
    using K = ArithConst::K;
    ArithConst r;
    if (a.k == K::F64 || b.k == K::F64) { r.k = K::F64; return r; }
    if (a.k == K::F32 || b.k == K::F32) { r.k = K::F32; return r; }
    a = promoteInteger(a); b = promoteInteger(b);
    r.k = K::Int;
    if (a.uns == b.uns) { r.bits = std::max(a.bits, b.bits); r.uns = a.uns; return r; }
    const auto& u = a.uns ? a : b;
    const auto& s = a.uns ? b : a;
    if (u.bits >= s.bits) { r.bits = u.bits; r.uns = true; }
    else                  { r.bits = s.bits; r.uns = false; }
    return r;
}

bool ModuleCodegen::arithTypeOf(const wvmcc::parser::TypeNodePtr& type, ArithConst& out) const {
    using TK = wvmcc::parser::TypeNode::Kind;
    using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
    auto t = unwrapQual(type);
    if (!t) return false;
    out = ArithConst{};
    if (t->kind == TK::Enum) { out.k = ArithConst::K::Int; out.bits = 32; out.uns = false; return true; }
    if (t->kind != TK::Builtin) return false;
    for (auto s : t->simple)
        if (s == STS::Void || s == STS::Complex || s == STS::Imaginary) return false;
    auto wt = typeMap_.toWasmType(t);
    if (wt.kind == WasmVM::ValueType::f32) { out.k = ArithConst::K::F32; return true; }
    if (wt.kind == WasmVM::ValueType::f64) { out.k = ArithConst::K::F64; return true; }
    if (wt.kind != WasmVM::ValueType::i32 && wt.kind != WasmVM::ValueType::i64) return false;
    size_t sz = typeMap_.byteSize(t);
    if (sz != 1 && sz != 2 && sz != 4 && sz != 8) return false;
    out.k = ArithConst::K::Int;
    out.bits = (unsigned)(sz * 8);
    for (auto s : t->simple) if (s == STS::Bool) out.isBool = true;
    out.uns = out.isBool || typeMap_.isUnsignedScalarInteger(t);
    return true;
}

bool ModuleCodegen::convertArithConst(const ArithConst& v, const ArithConst& to, ArithConst& out) {
    using K = ArithConst::K;
    out = to;
    if (to.k == K::Int) {
        if (v.k == K::Int) {
            if (to.isBool) { out.i = v.i != 0; return true; }       // 6.3.1.2
            out.i = fitInteger(v.i, to.bits, to.uns);                // 6.3.1.3
            return true;
        }
        double x = v.k == K::F32 ? (double)v.f : v.d;
        if (std::isnan(x)) return to.isBool ? (out.i = 1, true) : false;
        if (to.isBool) { out.i = x != 0.0; return true; }            // 6.3.1.2
        // 6.3.1.4p1: discard the fraction; a value that does not fit is
        // undefined, so it is not folded.
        double tx = std::trunc(x);
        double lo, hi; // the valid range is lo <= tx < hi
        if (to.uns) { lo = 0.0; hi = std::ldexp(1.0, (int)to.bits); }
        else { lo = -std::ldexp(1.0, (int)to.bits - 1); hi = std::ldexp(1.0, (int)to.bits - 1); }
        if (!(tx >= lo && tx < hi)) return false;
        if (to.uns && to.bits == 64) out.i = (std::int64_t)(std::uint64_t)tx;
        else out.i = (std::int64_t)tx;
        return true;
    }
    // To a floating type (6.3.1.4p2, 6.3.1.5): one correctly rounded step.
    if (v.k == K::Int) {
        bool u64 = v.uns && v.bits == 64;
        if (to.k == K::F32) out.f = u64 ? (float)(std::uint64_t)v.i : (float)v.i;
        else                out.d = u64 ? (double)(std::uint64_t)v.i : (double)v.i;
        return true;
    }
    if (to.k == K::F32) out.f = v.k == K::F32 ? v.f : (float)v.d;
    else                out.d = v.k == K::F64 ? v.d : (double)v.f;
    return true;
}

bool ModuleCodegen::foldArithConst(const wvmcc::parser::ExprPtr& e, ArithConst& out) const {
    using K = wvmcc::parser::Expr::Kind;
    using AK = ArithConst::K;
    if (!e) return false;
    switch (e->kind) {
    case K::Float: {
        const auto& fl = static_cast<const wvmcc::parser::FloatLiteral&>(*e);
        out = ArithConst{};
        // The same value the generated code uses for the literal.
        if (fl.isFloat) { out.k = AK::F32; out.f = (float)fl.value; }
        else            { out.k = AK::F64; out.d = fl.value; }
        return true;
    }
    case K::Integer: {
        const auto& il = static_cast<const wvmcc::parser::IntegerLiteral&>(*e);
        out = ArithConst{};
        out.bits = (il.isLong || il.isLongLong) ? 64 : 32;
        out.uns = il.isUnsigned;
        out.i = fitInteger(il.value, out.bits, out.uns);
        return true;
    }
    case K::Char: {
        // A character constant has type int; a u'' one char16_t, which
        // promotes to int; a U'' one char32_t (unsigned int); an L'' one
        // wchar_t (int) (6.4.4.4p10, p11).
        const auto& cl = static_cast<const wvmcc::parser::CharLiteral&>(*e);
        auto v = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(e);
        if (!v) return false;
        out = ArithConst{};
        out.uns = cl.prefix == 'U';
        out.i = fitInteger(*v, 32, out.uns);
        return true;
    }
    case K::Ident: {
        // An enumeration constant (int, 6.4.4.3p2).
        auto v = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(e);
        if (!v) return false;
        out = ArithConst{};
        out.i = fitInteger(*v, 32, false);
        return true;
    }
    case K::Sizeof:
    case K::AlignOf: {
        // size_t, which is unsigned long (64 bits) in wvmcc.
        auto v = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(e);
        if (!v) return false;
        out = ArithConst{};
        out.bits = 64; out.uns = true; out.i = *v;
        return true;
    }
    case K::Cast: {
        const auto& c = static_cast<const wvmcc::parser::CastExpr&>(*e);
        ArithConst to, v;
        if (!arithTypeOf(c.type, to)) return false;
        if (!foldArithConst(c.expr, v)) return false;
        return convertArithConst(v, to, out);
    }
    case K::Unary: {
        const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*e);
        if (u.op != "+" && u.op != "-") return false;
        ArithConst v;
        if (!foldArithConst(u.rhs, v)) return false;
        v = promoteInteger(v);
        out = v;
        if (u.op == "+") return true;
        if (v.k == AK::F32) { out.f = -v.f; return true; }
        if (v.k == AK::F64) { out.d = -v.d; return true; }
        if (!v.uns && v.i == (v.bits == 64 ? INT64_MIN : (std::int64_t)INT32_MIN))
            return false; // signed overflow is undefined (6.5p5)
        out.i = fitInteger((std::int64_t)(0 - (std::uint64_t)v.i), v.bits, v.uns);
        return true;
    }
    case K::Binary: {
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*e);
        if (b.op != "+" && b.op != "-" && b.op != "*" && b.op != "/") return false;
        ArithConst l, r;
        if (!foldArithConst(b.lhs, l) || !foldArithConst(b.rhs, r)) return false;
        ArithConst ct = commonArithType(l, r);
        ArithConst lc, rc;
        if (!convertArithConst(l, ct, lc) || !convertArithConst(r, ct, rc)) return false;
        out = ct;
        // One operation per statement, in the operands' common type, so
        // nothing is fused or kept at a wider precision (FLT_EVAL_METHOD 0,
        // no contraction: docs/spec.md).
        if (ct.k == AK::F32) {
            float x = lc.f, y = rc.f, z;
            if (b.op == "+") z = x + y;
            else if (b.op == "-") z = x - y;
            else if (b.op == "*") z = x * y;
            else z = x / y;
            out.f = z;
            return true;
        }
        if (ct.k == AK::F64) {
            double x = lc.d, y = rc.d, z;
            if (b.op == "+") z = x + y;
            else if (b.op == "-") z = x - y;
            else if (b.op == "*") z = x * y;
            else z = x / y;
            out.d = z;
            return true;
        }
        // Integer operands only: let the integer evaluator do it when it can
        // (it already follows C's rules); otherwise, for an operand that came
        // from a floating expression, compute + - * / here.
        if (auto v = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(e)) {
            out.i = fitInteger(*v, ct.bits, ct.uns);
            return true;
        }
        if (ct.uns) {
            std::uint64_t x = (std::uint64_t)lc.i, y = (std::uint64_t)rc.i, z;
            if (b.op == "+") z = x + y;
            else if (b.op == "-") z = x - y;
            else if (b.op == "*") z = x * y;
            else { if (y == 0) return false; z = x / y; }
            out.i = fitInteger((std::int64_t)z, ct.bits, true);
            return true;
        }
        // Signed: the result must fit (6.5p5), and division by zero is
        // undefined (6.5.5p5).
        __int128 x = lc.i, y = rc.i, z;
        if (b.op == "+") z = x + y;
        else if (b.op == "-") z = x - y;
        else if (b.op == "*") z = x * y;
        else { if (y == 0) return false; z = x / y; }
        __int128 lo = ct.bits == 64 ? (__int128)INT64_MIN : (__int128)INT32_MIN;
        __int128 hi = ct.bits == 64 ? (__int128)INT64_MAX : (__int128)INT32_MAX;
        if (z < lo || z > hi) return false;
        out.i = (std::int64_t)z;
        return true;
    }
    default:
        return false;
    }
}

std::optional<std::pair<size_t, wvmcc::parser::TypeNodePtr>>
ModuleCodegen::descendDesignators(size_t off, wvmcc::parser::TypeNodePtr type,
                                  const std::vector<wvmcc::parser::Designator>& ds,
                                  size_t from, BitFieldInfo* lastBit) {
    using TK = wvmcc::parser::TypeNode::Kind;
    using DK = wvmcc::parser::Designator::Kind;
    for (size_t i = from; i < ds.size(); ++i) {
        auto t = unwrapQual(type);
        if (!t) return std::nullopt;
        if (lastBit) *lastBit = BitFieldInfo{};
        if (ds[i].kind == DK::Index) {
            if (t->kind != TK::Array || !t->element || !ds[i].index) return std::nullopt;
            auto k = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(*ds[i].index);
            size_t esz = typeMap_.byteSize(t->element);
            if (!k || *k < 0 || esz == 0) return std::nullopt;
            if (t->sizeExpr && (size_t)*k >= typeMap_.byteSize(t) / esz) return std::nullopt;
            off += (size_t)*k * esz;
            type = t->element;
        } else {
            if (t->kind != TK::Struct && t->kind != TK::Union) return std::nullopt;
            auto ft = typeMap_.getFieldType(t, ds[i].member);
            if (!ft) return std::nullopt;
            off += typeMap_.getFieldOffset(t, ds[i].member);
            if (lastBit) *lastBit = typeMap_.getFieldBitInfo(t, ds[i].member);
            type = ft;
        }
    }
    return std::make_pair(off, type);
}

bool ModuleCodegen::encodeConstInit(const wvmcc::parser::TypeNodePtr& type,
                                    const wvmcc::parser::InitializerPtr& init,
                                    size_t base, std::vector<std::byte>& out) {
    using TK = wvmcc::parser::TypeNode::Kind;
    if (!type || !init) return false;

    // Unwrap a top-level cv-qualifier wrapper to reach the real shape.
    auto t = type;
    while (t && t->kind == TK::Qualified && t->pointee) t = t->pointee;
    if (!t) return false;

    // Scalar (Expr) initializer — possibly brace-wrapped (`int x = {5};`).
    if (init->kind == wvmcc::parser::Initializer::Kind::Expr) {
        if (!init->expr) return false;
        // A char array initialized by a string literal (6.7.9p14): copy the
        // literal's bytes into the array; a NUL terminator (and any further
        // padding) is the zero already present in `out`. `char a[]="abc"` (size
        // incl. NUL) and the truncating `char b[3]="abc"` both fall out of the
        // min() below (LANG-6.7.9-09).
        if (t->kind == TK::Array && t->element
            && init->expr->kind == wvmcc::parser::Expr::Kind::String) {
            const auto& sl = static_cast<const wvmcc::parser::StringLiteral&>(*init->expr);
            size_t elemSize = typeMap_.byteSize(t->element);
            size_t arrayBytes = typeMap_.byteSize(t);
            if (elemSize == 0 || base + arrayBytes > out.size()) return false;
            // One array element per literal element (#168: a u""/U""/L""
            // literal's elements are its UTF-16/UTF-32 code units), written
            // little-endian in `elemSize` bytes. A NUL terminator and any
            // padding are the zeros already present in `out`.
            size_t nchars = std::min(sl.elementCount(), arrayBytes / elemSize);
            for (size_t i = 0; i < nchars; ++i) {
                std::uint64_t cv = (std::uint64_t)sl.element(i);
                for (size_t b = 0; b < elemSize; ++b)
                    out[base + i * elemSize + b] = std::byte((cv >> (8 * b)) & 0xFF);
            }
            return true;
        }
        if (t->kind == TK::Array || t->kind == TK::Struct || t->kind == TK::Union)
            return false; // aggregate initialized by a scalar expr — unsupported
        size_t sz = typeMap_.byteSize(t);
        if (sz == 0) sz = 4;
        bool isFloat = false, isBool = false;
        if (t->kind == TK::Builtin) {
            using STS = wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier;
            for (auto s : t->simple) {
                if (s == STS::Float || s == STS::Double) isFloat = true;
                if (s == STS::Bool) isBool = true;
            }
        }
        if (base + sz > out.size()) return false;
        std::vector<std::byte> tmp(sz, std::byte{0});
        if (isBool) {
            // #243: converting a scalar to _Bool gives 0 if it compares equal
            // to 0, otherwise 1 (6.3.1.2p1) -- not the integer's low byte. A
            // floating value goes to the #228 fold below, which converts it
            // the same way.
            if (auto v = wvmcc::parser::ConstExprEvaluator::foldIntegerArithmeticConstant(init->expr)) {
                for (size_t i = 0; i < sz; ++i) out[base + i] = std::byte{0};
                out[base] = std::byte(*v != 0 ? 1 : 0);
                return true;
            }
        } else if (encodeScalarConstInit(init->expr, sz, isFloat, tmp)) {
            for (size_t i = 0; i < sz; ++i) out[base + i] = tmp[i];
            return true;
        }
        // #228: an arithmetic constant expression with floating operands
        // (or a floating value converted to an integer type), folded in the
        // types the generated code would compute it in.
        ArithConst target, value, conv;
        if (arithTypeOf(t, target) && foldArithConst(init->expr, value)
            && convertArithConst(value, target, conv)
            && (target.k != ArithConst::K::Int || target.bits / 8 == sz)) {
            std::uint64_t bits = 0;
            if (conv.k == ArithConst::K::F32) {
                std::uint32_t w; std::memcpy(&w, &conv.f, 4); bits = w;
            } else if (conv.k == ArithConst::K::F64) {
                std::memcpy(&bits, &conv.d, 8);
            } else {
                bits = (std::uint64_t)conv.i;
            }
            for (size_t i = 0; i < sz && i < 8; ++i)
                out[base + i] = std::byte((bits >> (8 * i)) & 0xFF);
            return true;
        }
        // LANG-6.6-06: address constant (&obj, array/function decay, &arr[k],
        // arr + k, &s.m). Bake the link-time i64 value and record the site so
        // the linker rebases it when this TU's data / funcref table is merged.
        if (auto ac = evalAddressConstInit(init->expr)) {
            if (isBool) {
                // #243: an address constant converted to _Bool is 1. The
                // address of an object or a function never compares equal to
                // a null pointer (6.3.1.2p1, 6.5.9p6), so no relocation is
                // needed: the value does not depend on where the linker puts it.
                for (size_t i = 0; i < sz; ++i) out[base + i] = std::byte{0};
                out[base] = std::byte{1};
                return true;
            }
            auto uv = (std::uint64_t)ac->value;
            for (size_t i = 0; i < sz && i < 8; ++i)
                out[base + i] = std::byte((uv >> (8 * i)) & 0xFF);
            pendingAddrSites_.push_back({base, ac->isFuncPtr, ac->sym});
            return true;
        }
        // #229: an integer constant cast to a pointer type (6.6p9). The
        // pointer gets the integer's value, converted as the generated code
        // converts it at run time: sign-extended from a signed type,
        // zero-extended from an unsigned one, to the 8 bytes of a pointer.
        // It is not an address in this TU, so no relocation is recorded.
        if (t->kind == TK::Pointer) {
            using EK = wvmcc::parser::Expr::Kind;
            auto e = init->expr;
            bool peeled = false;
            // Peel pointer casts: a cast to a pointer type, or to a typedef
            // name the parser left unresolved (a pointer or aggregate typedef;
            // a scalar typedef is resolved to its builtin type).
            while (e && e->kind == EK::Cast) {
                const auto& c = static_cast<const wvmcc::parser::CastExpr&>(*e);
                auto ct = unwrapQual(c.type);
                bool ptrCast = ct && (ct->kind == TK::Pointer
                    || (ct->kind == TK::Builtin && ct->simple.empty()));
                if (!ptrCast) break;
                e = c.expr;
                peeled = true;
            }
            if (peeled) {
                if (auto v = wvmcc::parser::ConstExprEvaluator::foldIntegerArithmeticConstant(e)) {
                    auto uv = (std::uint64_t)(std::int64_t)*v;
                    for (size_t i = 0; i < sz && i < 8; ++i)
                        out[base + i] = std::byte((uv >> (8 * i)) & 0xFF);
                    return true;
                }
            }
        }
        return false;
    }

    // Braced list initializer.
    const auto& clauses = init->clauses;
    // #288: `{ "abc" }` for a character array member or element is "abc"
    // (6.7.9p14); taken element by element, the string was the value of
    // element 0, which got the low byte of its address.
    if (isBracedStringForCharArray(t, init, typeMap_))
        return encodeConstInit(t, clauses[0].init, base, out);
    if (t->kind == TK::Array) {
        auto elemType = t->element;
        if (!elemType) return false;
        size_t elemSize = typeMap_.byteSize(elemType);
        if (elemSize == 0) return false;
        // Element index the next clause initializes; an index designator `[k]`
        // repositions it (6.7.9p17,p18), and a later clause for the same index
        // overrides the earlier one (p19) — which falls out naturally because
        // `out` is simply rewritten. #171: a nested designator (`[k].m`,
        // `[k][j]`) descends into the element.
        size_t cursor = 0;
        for (const auto& cl : clauses) {
            if (!cl.designators.empty()) {
                if (cl.designators.front().kind != wvmcc::parser::Designator::Kind::Index
                    || !cl.designators.front().index)
                    return false;
                auto vi = wvmcc::parser::ConstExprEvaluator::evalIntegerConstantExpr(
                    cl.designators.front().index.value());
                if (!vi.has_value()) return false;
                cursor = (size_t)*vi;
            }
            if (cl.init) {
                BitFieldInfo lastBit;
                auto sub = descendDesignators(base + cursor * elemSize, elemType,
                                              cl.designators, 1, &lastBit);
                if (!sub) return false;
                // #208: `[k].bf` names a bit-field of the element.
                if (lastBit.isBitfield) {
                    if (!encodeBitfieldConstInit(sub->second, cl.init, lastBit, sub->first, out))
                        return false;
                } else if (!encodeConstInit(sub->second, cl.init, sub->first, out))
                    return false;
            }
            cursor += 1;
        }
        return true;
    }
    if (t->kind == TK::Struct || t->kind == TK::Union) {
        // #197: members in declaration order, an anonymous member being one.
        const auto slots = typeMap_.getMemberSlots(t);
        size_t limit = (t->kind == TK::Union) ? 1 : slots.size();
        // Member index the next clause initializes; a member designator `.m`
        // repositions it to that member (6.7.9p17,p18). #171: a nested
        // designator (`.m.n`, `.m[k]`) descends into the member. #197: a
        // designator for a member of an anonymous member selects the anonymous
        // member and descends into it.
        size_t cursor = 0;
        for (const auto& cl : clauses) {
            std::vector<size_t> path;
            if (!cl.designators.empty()) {
                if (cl.designators.front().kind != wvmcc::parser::Designator::Kind::Member)
                    return false;
                path = typeMap_.findMemberPath(t, cl.designators.front().member);
                if (path.empty()) return false;
                cursor = path.front();
            }
            // #196: `limit` (one member for a union) applies to positional
            // values; a designator may name any member (6.7.9p7).
            if (cursor >= slots.size() || (cl.designators.empty() && cursor >= limit)) break;
            if (cl.init) {
                auto fieldType   = slots[cursor].type;
                size_t fieldOff  = base + slots[cursor].offset;
                BitFieldInfo bit = slots[cursor].bit;
                for (size_t k = 1; k < path.size() && fieldType; ++k) {
                    const auto inner = typeMap_.getMemberSlots(fieldType);
                    fieldOff += inner[path[k]].offset;
                    bit = inner[path[k]].bit;
                    fieldType = inner[path[k]].type;
                }
                if (!fieldType) return false;
                BitFieldInfo lastBit;
                auto sub = descendDesignators(fieldOff, fieldType, cl.designators, 1, &lastBit);
                if (!sub) return false;
                // #208: a bit-field takes only its own bits of the unit.
                if (cl.designators.size() > 1) bit = lastBit;
                if (bit.isBitfield) {
                    if (!encodeBitfieldConstInit(sub->second, cl.init, bit, sub->first, out))
                        return false;
                } else if (!encodeConstInit(sub->second, cl.init, sub->first, out))
                    return false;
            }
            cursor += 1;
        }
        return true;
    }
    // Scalar with a single-element brace list: `int x = {5};`
    if (!clauses.empty() && clauses[0].init)
        return encodeConstInit(t, clauses[0].init, base, out);
    return false;
}

void ModuleCodegen::registerGlobalVars(const wvmcc::parser::TranslationUnitPtr& tu) {
    // Runtime globals: C references to these names resolve to global.get /
    // global.set on the imported/defined Wasm globals reserved in
    // setupGlobals(). __heap_base is const (read-only); __stack_pointer is
    // mutable. Their C type is `unsigned long` (i64 pointer-width).
    auto i64Type = []() {
        auto tn = wvmcc::parser::make_ast<wvmcc::parser::TypeNode>();
        tn->kind = wvmcc::parser::TypeNode::Kind::Builtin;
        tn->simple.push_back(
            wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Unsigned);
        tn->simple.push_back(
            wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Long);
        return tn;
    };
    if (heapBaseGlobalIdx_ >= 0) {
        GlobalScalar gs; gs.type = i64Type(); gs.isMutable = false;
        gs.globalIndex = heapBaseGlobalIdx_;
        symbolTable_.define("__heap_base", gs);
    }
    if (stackPtrGlobalIdx_ >= 0) {
        GlobalScalar gs; gs.type = i64Type(); gs.isMutable = true;
        gs.globalIndex = stackPtrGlobalIdx_;
        symbolTable_.define("__stack_pointer", gs);
    }

    if (!tu) return;
    // Two passes so a real definition always wins over an `extern` declaration
    // of the same name, regardless of source order. A header's
    // `extern FILE *stdout;` would otherwise register `stdout` as an imported
    // address-global, and the later defining `FILE *stdout = &__stdout;` would
    // be dropped as "already registered" — leaving the symbol unexported.
    auto isExternRef = [](const wvmcc::parser::DeclarationPtr& d) {
        return d && d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern);
    };
    for (int pass = 0; pass < 2; ++pass) {
        const bool wantExtern = (pass == 1);
        for (const auto& external : tu->externals) {
            if (!external) continue;
            if (auto d = std::get_if<wvmcc::parser::DeclarationPtr>(&external->decl)) {
                if (*d && isExternRef(*d) == wantExtern) registerGlobalVar(*d);
            }
        }
    }
    // #227: every definition is registered now; encode once more the
    // initializers that failed during registration. #256: one that still
    // fails was accepted by semantic analysis as a constant, but this codegen
    // cannot encode it yet. Its storage is left zeroed and the compile goes
    // on, with a warning at the initializer (Owner ruling: keep the zero, warn).
    // Each object is retried once, so it is warned about once.
    auto retry = std::move(retryInits_);
    retryInits_.clear();
    for (const auto& p : retry) {
        if (encodeAndEmitInit(p)) continue;
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Warning;
        d.message = "initializer of '" + getFuncName(p.decl->declarator)
                  + "' cannot be encoded by wvmcc yet; the object is zero-initialized";
        d.span = (*p.decl->initializer)->span;
        diagnostics_.push_back(std::move(d));
    }
}

uint8_t ModuleCodegen::readPlacementMemidx(const wvmcc::parser::DeclarationPtr& decl) {
    for (const auto& a : decl->gnuAttributes) {
        if (a.name != "wvmcc_memidx") continue;
        auto reject = [&](const std::string& msg) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = msg;
            d.span = decl->span;
            diagnostics_.push_back(std::move(d));
        };
        if (a.intArgs.empty()) { reject("internal error: wvmcc_memidx requires an integer memory index"); return 0; }
        long long n = a.intArgs.front();
        if (n < 2 || n > 14) {
            reject("internal error: wvmcc_memidx index must be in 2..14 (0/1 reserved, 15 is the function-pointer tag)");
            return 0;
        }
        ensureMemory((uint8_t)n);
        return (uint8_t)n;
    }
    return 0;
}

void ModuleCodegen::registerGlobalVar(const wvmcc::parser::DeclarationPtr& decl) {
    if (!decl || !decl->declarator) return; // type-only decl (e.g. struct def)
    // Function declarators are prototypes — handled by registerFunctionDecl.
    if (decl->declarator->kind == wvmcc::parser::Declarator::Kind::Function) return;

    std::string name = getFuncName(decl->declarator);
    if (name.empty()) return;

    // `typedef` introduces no object.
    if (decl->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)) return;

    // __attribute__((wvmcc_memidx(N))): place this object in linear memory N
    // (2..14) instead of the default mem[0]. Honored on both the defining
    // declaration and an `extern` reference (so an annotated extern resolves to
    // the right memory cross-TU).
    uint8_t memidx = readPlacementMemidx(decl);

    // `extern` (or a bare prototype) declares a reference, not a definition — no
    // storage in this TU. In Linkable mode we model it the same way `extern`
    // functions and the env system globals are modelled: import a Wasm global
    // `(import "env" <name> (global i64))` that carries the variable's address,
    // and emit `global.get` at each use. The linker resolves that import to the
    // defining TU's exported address-global by name. In Freestanding mode there
    // is no other TU to resolve against, so a reference is genuinely undeclared
    // (codegen's diagnostic handles it).
    if (decl->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
        if (compileMode_ != CompileMode::Linkable) return;
        if (symbolTable_.lookup(name).has_value()) return;
        auto externType = semantic_.canonicalTypeRepr(decl->specifiers, decl->declarator);
        if (!externType) return;

        WasmVM::WasmImport imp;
        imp.module = "env";
        imp.name = name;
        imp.desc = WasmVM::GlobalType{WasmVM::GlobalType::constant, WasmVM::ValueType::i64};
        WasmVM::index_t gidx = importedGlobalCount(); // index before pushing
        module_.imports.push_back(imp);

        GlobalMem gm;
        gm.type = externType;
        gm.dataSegmentIndex = -1;
        gm.address = 0;
        gm.isImport = true;
        gm.name = name;
        gm.importGlobalIndex = (int)gidx;
        gm.memidx = memidx; // annotated extern -> deref/access targets memory N
        symbolTable_.define(name, gm);
        return;
    }

    std::shared_ptr<wvmcc::parser::TypeNode> typeNode;
    size_t addr = 0;
    size_t size = 0;

    if (auto existing = symbolTable_.lookup(name); existing.has_value()) {
        // Already registered (a runtime global, an earlier tentative definition,
        // or an earlier initialized one). Per 6.9.2 the tentative definitions
        // share the storage of the single initialized definition; so the only
        // declaration with work left to do is one that carries an initializer —
        // apply it to the existing storage. Repeated tentatives are no-ops.
        if (!decl->initializer || !*decl->initializer) return;
        auto* gm = std::get_if<GlobalMem>(&*existing);
        if (!gm || gm->isImport) return; // imported extern: no local storage
        typeNode = gm->type;
        addr = gm->address;
        memidx = gm->memidx; // honor the placement chosen at first definition
        size = typeMap_.byteSize(typeNode);
        if (size == 0) size = 4;
    } else {
        typeNode = semantic_.canonicalTypeRepr(decl->specifiers, decl->declarator);
        if (!typeNode) return;

        size = typeMap_.byteSize(typeNode);
        size_t align = typeMap_.byteAlignment(typeNode);
        if (size == 0) size = 4;
        if (align == 0) align = 4;
        // #169: a declared _Alignas raises the placement alignment.
        align = std::max(align, (size_t)std::max(0LL,
            wvmcc::parser::ConstExprEvaluator::declaredAlignment(decl->specifiers)));

        addr = dataAllocator_.allocate(size, align);

        GlobalMem gm;
        gm.type = typeNode;
        gm.dataSegmentIndex = -1;
        gm.address = addr;
        gm.name = name;
        gm.memidx = memidx;
        symbolTable_.define(name, gm);

        // Export this definition's address as a Wasm global so other TUs'
        // `extern` references resolve to it at link time. Materialized after
        // firstPass (once all global imports are counted) so the index is stable.
        // A `static` object has internal linkage (6.2.2p3): no other TU may
        // name it, so it gets no address-global (#151). Its own TU addresses
        // it by relocated constant, which the linker rebases without an export.
        const bool internalLinkage =
            decl->specifiers.hasStorage(wvmcc::parser::StorageClass::Static);
        if (compileMode_ == CompileMode::Linkable && !internalLinkage) {
            exportedDataGlobals_.push_back({name, addr});
        }
    }

    // Initializer: C requires a constant expression at file scope. Encode
    // scalar and aggregate (`{...}`) constants into an active data segment;
    // zero-init (no initializer or `= 0`) needs no segment since linear memory
    // starts zeroed. A non-constant initializer is a semantic error; a
    // constant one this codegen cannot encode leaves storage zeroed, with a
    // warning (#256, registerGlobalVars).
    if (!decl->initializer || !*decl->initializer) return;

    // #227: an initializer naming an object defined later in the TU fails
    // here because that object is not registered yet; it is encoded again
    // once every definition is registered (registerGlobalVars).
    PendingInit p{decl, typeNode, addr, memidx, size, name};
    if (!encodeAndEmitInit(p)) retryInits_.push_back(std::move(p));
}

bool ModuleCodegen::encodeAndEmitInit(const PendingInit& p) {
    std::vector<std::byte> bytes(p.size, std::byte{0});
    pendingAddrSites_.clear();
    if (!encodeConstInit(p.type, *p.decl->initializer, 0, bytes)) {
        pendingAddrSites_.clear();
        return false;
    }
    // Skip an all-zero segment (memory is already zeroed).
    bool allZero = true;
    for (auto b : bytes) if (b != std::byte{0}) { allZero = false; break; }
    // #220: a site the linker fills in needs its segment even when the
    // addend (all the bytes hold so far) is zero.
    for (const auto& ps : pendingAddrSites_) if (!ps.sym.empty()) allZero = false;
    if (allZero) { pendingAddrSites_.clear(); return true; }

    WasmVM::WasmData seg;
    seg.mode.type = WasmVM::WasmData::DataMode::Mode::active;
    seg.mode.memidx = p.memidx;
    seg.mode.offset = WasmVM::Instr::I64_const{(WasmVM::i64_t)p.addr};
    seg.init = std::move(bytes);
    size_t dataIdx = module_.datas.size();
    module_.datas.push_back(std::move(seg));
    dataNames_[(WasmVM::index_t)dataIdx] = p.name;   // #339

    // LANG-6.6-06: register the address-constant sites encoded into this
    // segment so the linker rebases them. byteOffset is relative to base=0,
    // which is the segment's start (seg.init == the object's bytes).
    drainPendingAddrSites(dataIdx, pendingAddrSites_);
    pendingAddrSites_.clear();
    return true;
}

void ModuleCodegen::emitStringLiterals() {
    for (auto& seg : dataAllocator_.getDataSegments()) {
        // #339: named like the literal's data symbol, `$str.<address>`.
        const auto* off = seg.mode.offset
            ? std::get_if<WasmVM::Instr::I64_const>(&*seg.mode.offset) : nullptr;
        if (off) {
            dataNames_[(WasmVM::index_t)module_.datas.size()] =
                std::string("$str.") + std::to_string(off->value);
        }
        module_.datas.push_back(std::move(seg));
    }
}

// ---------------------------------------------------------------------------
// Hosted-environment support (issue #40)
// ---------------------------------------------------------------------------

void ModuleCodegen::scanForMain(const wvmcc::parser::TranslationUnitPtr& tu) {
    if (!tu) return;
    for (const auto& ext : tu->externals) {
        if (!ext) continue;
        auto fd = std::get_if<wvmcc::parser::FunctionDefPtr>(&ext->decl);
        if (!fd || !*fd) continue;
        std::string name = getFuncName((*fd)->declarator);
        if (name != "main") continue;
        hasMain_ = true;
        // Determine if main takes the (argc, argv) form by looking at the
        // function declarator's parameter list.
        if ((*fd)->declarator) {
            auto cur = (*fd)->declarator;
            while (cur && cur->kind != wvmcc::parser::Declarator::Kind::Function) {
                cur = cur->inner.has_value() ? *cur->inner : nullptr;
            }
            if (cur && cur->function.params.size() == 2) {
                mainHasArgv_ = true;
            }
        }
        return;
    }
}

void ModuleCodegen::injectSysProcImports() {
    auto imports = startwrapper::injectSysProcImports(module_, nextFuncIndex_);
    sysProcArgcIdx_    = (int)imports.argc;
    sysProcArgvLenIdx_ = (int)imports.argvLen;
    sysProcArgvIdx_    = (int)imports.argv;
    sysProcExitIdx_    = (int)imports.exit;
}

void ModuleCodegen::emitStartWrapper() {
    if (mainFuncIndex_ < 0) return;
    startwrapper::SysProcImports imports{
        (WasmVM::index_t)sysProcArgcIdx_,
        (WasmVM::index_t)sysProcArgvLenIdx_,
        (WasmVM::index_t)sysProcArgvIdx_,
        (WasmVM::index_t)sysProcExitIdx_,
    };
    startwrapper::emitStartWrapper(module_,
                                   imports,
                                   (WasmVM::index_t)mainFuncIndex_,
                                   mainHasArgv_,
                                   (WasmVM::index_t)stackGrowFuncIdx_);
}

} // namespace wvmcc::codegen
