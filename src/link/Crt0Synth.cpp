#include <cstdint>
#include "Crt0Synth.hpp"
#include "../WasmTypes.hpp"
#include "../codegen/StartWrapper.hpp"

#include <algorithm>
#include <optional>
#include <variant>

namespace wvmcc::link::crt0 {

namespace {

// Shift every defined / imported function-index reference in the module
// up by `shift`. Used to make room for sys_proc imports prepended at the
// start of the function index space.
void shiftFunctionIndices(WasmVM::WasmModule& m, WasmVM::index_t shift) {
    namespace Op = WasmVM::Opcode;
    auto shiftConstInstr = [&](WasmVM::ConstInstr& c) {
        std::visit([&](auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, WasmVM::Instr::Ref_func>) {
                v.index += shift;
            }
        }, c);
    };

    for (auto& f : m.funcs) {
        for (auto& instr : f.body) {
            switch (instr.opcode) {
                case Op::Call:
                case Op::Return_call:
                case Op::Ref_func: {
                    if (auto* oi = std::get_if<WasmVM::WasmInstr::OneIdx>(&instr.imm)) {
                        oi->index += shift;
                    }
                    break;
                }
                default: break;
            }
        }
    }
    for (auto& ex : m.exports) {
        if (ex.desc == WasmVM::WasmExport::DescType::func) ex.index += shift;
    }
    for (auto& e : m.elems) {
        for (auto& entry : e.elemlist) shiftConstInstr(entry);
    }
    for (auto& g : m.globals) {
        shiftConstInstr(g.init);
    }
    if (m.start.has_value()) {
        m.start = *m.start + shift;
    }
}

bool isEnvImport(const WasmVM::WasmImport& imp, const std::string& name) {
    return imp.module == "env" && imp.name == name;
}

// Pull main's funcidx and whether it takes (argc, argv) out of the merged
// output's exports + types. Returns std::nullopt if main isn't exported.
struct MainInfo {
    WasmVM::index_t funcIdx;
    bool hasArgv;
};
std::optional<MainInfo> findMain(const WasmVM::WasmModule& m) {
    for (const auto& ex : m.exports) {
        if (ex.name == "main" && ex.desc == WasmVM::WasmExport::DescType::func) {
            // Resolve typeidx via the function's body slot. Function index
            // space layout: imports first, then defined funcs.
            WasmVM::index_t funcImports = 0;
            for (const auto& imp : m.imports) {
                if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++funcImports;
            }
            if (ex.index < funcImports) {
                // Imported main? Shouldn't happen for linked binaries.
                return std::nullopt;
            }
            WasmVM::index_t defIdx = ex.index - funcImports;
            if (defIdx >= m.funcs.size()) return std::nullopt;
            WasmVM::index_t typeidx = m.funcs[defIdx].typeidx;
            if (typeidx >= m.types.size()) return std::nullopt;
            if (!wvmcc::isPlainFuncType(m.types[typeidx])) return std::nullopt;
            const auto& ft = m.types[typeidx].func();
            // hasArgv when first two params are (i32, i64) (per M1 ABI).
            bool hasArgv = ft.params.size() == 2 &&
                           ft.params[0] == WasmVM::ValueType::i32 &&
                           ft.params[1] == WasmVM::ValueType::i64;
            return MainInfo{ex.index, hasArgv};
        }
    }
    return std::nullopt;
}

// Look up a defined (non-imported) function export by name, returning its
// function index. Used to discover libc's optional `__stdio_exit` cleanup so
// crt0 can call it on normal termination — present only when stdio was linked.
std::optional<WasmVM::index_t> findExportedFunc(const WasmVM::WasmModule& m,
                                                const std::string& name) {
    for (const auto& ex : m.exports) {
        if (ex.name == name && ex.desc == WasmVM::WasmExport::DescType::func) {
            return ex.index;
        }
    }
    return std::nullopt;
}

} // namespace

void synthesize(LinkContext& ctx) {
    auto& m = ctx.output;

    // This function does two separable jobs, and `-nostdlib` opts out of only
    // the second one:
    //
    //   1-2. Materialise runtime state: drop the `env.__*` mem/global imports
    //        and define them locally. **Every linkable module needs this**, and
    //        no program can do it for itself -- there is no way to define
    //        `mem[0]` from C. `env.__*` is this compiler's internal declaration
    //        mechanism (docs/codegen.md), consumed by the link step, never an
    //        interface an embedder is meant to satisfy.
    //   3-4. The process ABI: the `sys_proc` imports and a start wrapper that
    //        calls `main` and forwards to `sys_proc.exit`. **This is what
    //        `-nostdlib` means** -- no libc, no `main`, the host provides the
    //        environment.
    //
    // The opt-out used to sit at the top of this function and skipped all four,
    // so a `-nostdlib` module came out with no memories at all and four
    // unresolvable `env.__*` imports. Nothing provides those: they are not a
    // host module, and adding one would be worse than the bug, since
    // `__stack_pointer` is a *mutable global* and sharing it would give two
    // unrelated modules one stack pointer.

    // ----- 1. Drop env.__* imports of mem/global kind. They'll be
    //          replaced by local definitions at the same index positions.
    //          Memory imports are env.__linear_memory (mem[0]),
    //          env.__stack_memory (mem[1]) and, for wvmcc_memidx(N) placements,
    //          env.__memory_N (mem[N]). Count them so we recreate exactly as
    //          many local memories, preserving every memory index.
    WasmVM::index_t droppedMems = 0;
    {
        std::vector<WasmVM::WasmImport> kept;
        kept.reserve(m.imports.size());
        for (const auto& imp : m.imports) {
            const bool isMem    = std::holds_alternative<WasmVM::MemType>(imp.desc);
            const bool isGlobal = std::holds_alternative<WasmVM::GlobalType>(imp.desc);
            if (isMem && imp.module == "env" &&
                (imp.name == "__linear_memory" || imp.name == "__stack_memory" ||
                 imp.name.rfind("__memory_", 0) == 0)) {
                ++droppedMems;
                continue; // drop
            }
            if (isGlobal && imp.module == "env" &&
                (imp.name == "__stack_pointer" || imp.name == "__heap_base")) {
                continue; // drop
            }
            kept.push_back(imp);
        }
        m.imports = std::move(kept);
    }

    // ----- 2. Add local mems and globals. mem[0] = heap, mem[1] = stack, and
    //          mem[2..] = wvmcc_memidx(N) placement memories (one per dropped
    //          env memory import). All use the M1 size (1 page each).
    //          __heap_base is computed from the merged mem[0] data top (data
    //          segments still carry their TU-local offsets — M2-L8 rebases
    //          multi-TU; single-TU is already correct).
    auto memTy = []() {
        WasmVM::MemType t;
        t.min = 1;
        t.is64 = true;
        return t;
    }();
    if (droppedMems < 2) droppedMems = 2; // heap + stack always exist
    // Linkable inputs carry no local memories, so the merged module has none
    // here; prepend `droppedMems` local memories at indices 0..droppedMems-1.
    for (WasmVM::index_t i = 0; i < droppedMems; ++i) {
        m.mems.insert(m.mems.begin() + i, memTy);
    }

    // #300: mem[1] (shadow stack) keeps its one page and grows on demand; the
    // stack pointer starts at 0 and the stack grows upward, the crt0 argv[]
    // block first (StartWrapper).
    {
        WasmVM::WasmGlobal sp;
        sp.type = WasmVM::GlobalType{WasmVM::GlobalType::variable,
                                     WasmVM::ValueType::i64};
        sp.init = WasmVM::Instr::I64_const{0};
        m.globals.insert(m.globals.begin(), sp);
        // #339: named like the import it replaces.
        auto& gn = ctx.definedNames.globals;
        gn.insert(gn.begin(), std::optional<std::string>("__stack_pointer"));
    }
    // Heap base: const i64 = round_up_8(max data-segment end).
    {
        uint64_t top = 0;
        for (const auto& d : m.datas) {
            // Only mem[0] holds the heap; placement memories (mem[2..]) have
            // their own address spaces and must not inflate __heap_base.
            if (d.mode.memidx.value_or(0) != 0) continue;
            uint64_t base = 0;
            if (d.mode.offset.has_value()) {
                std::visit([&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, WasmVM::Instr::I64_const>) {
                        base = (uint64_t)v.value;
                    } else if constexpr (std::is_same_v<T, WasmVM::Instr::I32_const>) {
                        base = (uint64_t)v.value;
                    }
                }, *d.mode.offset);
            }
            uint64_t end = base + d.init.size();
            top = std::max(top, end);
        }
        top = (top + 7u) & ~uint64_t{7};
        WasmVM::WasmGlobal hb;
        hb.type = WasmVM::GlobalType{WasmVM::GlobalType::constant,
                                     WasmVM::ValueType::i64};
        hb.init = WasmVM::Instr::I64_const{(WasmVM::i64_t)top};
        m.globals.insert(m.globals.begin() + 1, hb);
        ctx.definedNames.globals.insert(ctx.definedNames.globals.begin() + 1,
                                        std::optional<std::string>("__heap_base"));   // #339

        // Size mem[0] to hold all static data (each Wasm page is 64 KiB); the
        // heap then grows from __heap_base within the rest of the last page.
        // The default was a hardcoded 1 page, so a TU with more than 64 KiB of
        // static data — e.g. a 65535-byte object plus other globals — exceeded
        // the declared memory and wasmvm failed to initialize it.
        if (!m.mems.empty()) {
            uint64_t pages = (top + 0xFFFFu) / 0x10000u;
            if (pages < 1) pages = 1;
            if ((uint64_t)m.mems[0].min < pages)
                m.mems[0].min = (decltype(m.mems[0].min))pages;
        }
    }

    // #162: --max-memory=N:PAGES. Applied once every minimum above is final,
    // so a maximum below what start-up already needs is caught here.
    for (const auto& [idx, maxPages] : ctx.opts.max_memory_pages) {
        const std::string flag = "--max-memory=" + std::to_string(idx) + ":"
                               + std::to_string(maxPages);
        if (idx >= m.mems.size()) {
            ctx.error("link: " + flag + ": the linked module has no memory "
                      + std::to_string(idx));
            continue;
        }
        auto& mem = m.mems[idx];
        if ((uint64_t)mem.min > maxPages) {
            ctx.error("link: " + flag + ": memory " + std::to_string(idx)
                      + " already needs " + std::to_string((uint64_t)mem.min)
                      + " pages at start-up");
            continue;
        }
        mem.max = (decltype(mem.min))maxPages;
    }

    // ===== The `-nostdlib` boundary =====
    //
    // Everything above materialises runtime state; everything below is the
    // process ABI. The cut is **here** rather than at the "step 3" comment
    // because the `main`-export removal just below is not part of step 2: it
    // exists only so the start wrapper's own export does not collide, and
    // running it without the wrapper would strip a `-nostdlib` module's `main`
    // export and give nothing back.
    if (ctx.opts.no_stdlib) {
        return;
    }

    auto mainInfo = findMain(m);
    if (!mainInfo) {
        ctx.error("link: no exported 'main' function found "
                  "(use -nostdlib if you don't need crt0)");
        return;
    }

    // #79: prefer terminating through libc `exit`, so returning from main runs
    // atexit handlers (including stdio's self-registered flush) exactly like an
    // explicit exit() call. The lazy-pull phase seeds `exit` for executables, so
    // it is present whenever libc is linked. Fall back to the direct
    // `__stdio_exit` flush when there is no libc exit.
    //
    // Captured **after** steps 1-2 and still pre-shift: those steps touch
    // memories, globals and imports of mem/global kind, none of which move a
    // function index. The `+kSysProcCount` adjustment below is what accounts
    // for the shift, and it must be the only one.
    auto exitInfo  = findExportedFunc(m, "exit");
    auto flushInfo = exitInfo ? std::nullopt : findExportedFunc(m, "__stdio_exit");
    // #300: the grow helper synthesizeStackGrow defined (and exported until
    // stripLinkOnlyExports) before import resolution.
    auto growInfo  = findExportedFunc(m, wvmcc::codegen::startwrapper::kStackGrowName);
    if (!growInfo) {
        ctx.error("link: internal error: no shadow-stack grow helper for the start wrapper");
        return;
    }

    // The codegen-side "main" export served as our hint to find main —
    // remove it now so the start wrapper's own "main" export doesn't
    // collide. (The start wrapper re-adds the export at the correct
    // post-shift index.)
    m.exports.erase(
        std::remove_if(m.exports.begin(), m.exports.end(),
            [](const WasmVM::WasmExport& ex) {
                return ex.name == "main" &&
                       ex.desc == WasmVM::WasmExport::DescType::func;
            }),
        m.exports.end());

    // ----- 3. Prepend sys_proc function imports. This shifts every
    //          existing function index by +4 (since 4 new function imports
    //          take positions 0..3 of the function index space).
    constexpr WasmVM::index_t kSysProcCount = 4;
    shiftFunctionIndices(m, kSysProcCount);

    // Build the 4 sys_proc imports by hand (M2-F's helper writes to a
    // module from scratch with `nextFuncIndex` starting at 0; here we
    // want to insert at the FRONT).
    auto makeSysProcImport = [&](const std::string& name,
                                 std::vector<WasmVM::ValueType> params,
                                 std::vector<WasmVM::ValueType> results) {
        WasmVM::FuncType ft;
        ft.params = std::move(params);
        ft.results = std::move(results);
        WasmVM::index_t typeidx = wvmcc::internFuncType(m, ft);
        WasmVM::WasmImport imp;
        imp.module = "sys_proc";
        imp.name = name;
        imp.desc = typeidx;
        return imp;
    };
    using VT = WasmVM::ValueType;
    std::vector<WasmVM::WasmImport> sysProcImports;
    sysProcImports.push_back(makeSysProcImport("argc",     {},                          {VT::i32}));
    sysProcImports.push_back(makeSysProcImport("argv_len", {VT::i32},                   {VT::i32}));
    sysProcImports.push_back(makeSysProcImport("argv",     {VT::i32, VT::i64, VT::i64}, {VT::i32}));
    sysProcImports.push_back(makeSysProcImport("exit",     {VT::i32},                   {}));
    m.imports.insert(m.imports.begin(),
                     sysProcImports.begin(), sysProcImports.end());

    // ----- 4. Emit the start wrapper. The M2-F helper is parameterized by
    //          the SysProcImports indices + main's funcidx + whether main
    //          takes argv.
    using namespace wvmcc::codegen::startwrapper;
    SysProcImports sp{0, 1, 2, 3};
    // main's funcidx was shifted earlier by +4; mainInfo.funcIdx holds the
    // pre-shift value, so add the shift.
    WasmVM::index_t mainShifted = mainInfo->funcIdx + kSysProcCount;
    std::optional<WasmVM::index_t> flushShifted;
    if (flushInfo) flushShifted = *flushInfo + kSysProcCount;
    std::optional<WasmVM::index_t> exitShifted;
    if (exitInfo) exitShifted = *exitInfo + kSysProcCount;
    emitStartWrapper(m, sp, mainShifted, mainInfo->hasArgv,
                     *growInfo + kSysProcCount, flushShifted, exitShifted);
}

void synthesizeStackGrow(LinkContext& ctx) {
    auto& m = ctx.output;
    namespace sw = wvmcc::codegen::startwrapper;
    // Already defined (exported) by an input: nothing to do.
    if (findExportedFunc(m, sw::kStackGrowName)) return;
    bool imported = false;
    for (const auto& imp : m.imports) {
        if (std::holds_alternative<WasmVM::index_t>(imp.desc) && isEnvImport(imp, sw::kStackGrowName))
            imported = true;
    }
    // The start wrapper needs it even when no TU imports it.
    if (!imported && ctx.opts.no_stdlib) return;

    // mem[1] is env.__stack_memory, the second memory crt0 materializes; its
    // index is its position among the memory imports (1 when absent).
    WasmVM::index_t stackMem = 1;
    {
        WasmVM::index_t memIdx = 0;
        for (const auto& imp : m.imports) {
            if (!std::holds_alternative<WasmVM::MemType>(imp.desc)) continue;
            if (isEnvImport(imp, "__stack_memory")) { stackMem = memIdx; break; }
            ++memIdx;
        }
    }
    WasmVM::index_t funcImports = 0;
    for (const auto& imp : m.imports)
        if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++funcImports;
    const WasmVM::index_t idx = funcImports + (WasmVM::index_t)m.funcs.size();
    m.funcs.push_back(sw::makeStackGrowFunc(m, stackMem));
    WasmVM::WasmExport ex;
    ex.name = sw::kStackGrowName;
    ex.desc = WasmVM::WasmExport::DescType::func;
    ex.index = idx;
    m.exports.push_back(ex);
    // Import resolution points every TU's env.__wvmcc_stack_grow at it; the
    // export itself is stripped with the other link-only symbols.
    ctx.linkOnlyExports.insert(sw::kStackGrowName);
}

} // namespace wvmcc::link::crt0
