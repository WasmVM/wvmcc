#include "Linker.hpp"
#include "LinkContext.hpp"
#include "ModuleMerge.hpp"
#include "Crt0Synth.hpp"
#include "SymbolResolver.hpp"
#include "LinkDiagnostics.hpp"
#include "RelocApply.hpp"
#include "MapWriter.hpp"
#include "ArchiveReader.hpp"

#include <WasmVM/opt.hpp>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>

namespace wvmcc::link {

// ---------------------------------------------------------------------------
// Phase stubs. Each lands in its own M2-L* issue; M2-L1 just wires the
// orchestration so the driver has a runnable plumbing skeleton.
// ---------------------------------------------------------------------------

namespace {

// Runtime imports that no archive member ever satisfies: host glue
// (sys_proc/sys_fs, bound at instantiation) and the crt0-provided env.__*
// runtime state (memories + stack/heap globals, materialized by phaseCrt0).
// Excluding them from the lazy-pull worklist avoids scanning archives for
// names that can never match an export.
//
// The env.__* set is *exactly* the four names crt0 replaces (see
// Crt0Synth.cpp) — matching every `__`-prefixed env name would wrongly skip
// real libc internals like `__stdio_exit`, leaving them unresolved because
// their defining TU is never pulled.
bool isRuntimeProvided(const WasmVM::WasmImport& imp) {
    if (imp.module == "sys_proc" || imp.module == "sys_fs") return true;
    if (imp.module == "env" &&
        (imp.name == "__linear_memory" || imp.name == "__stack_memory" ||
         imp.name == "__stack_pointer" || imp.name == "__heap_base" ||
         imp.name == "__wvmcc_stack_grow")) {   // #300: crt0::synthesizeStackGrow
        return true;
    }
    return false;
}

// Names imported by the merged output that no merged export satisfies yet —
// the set an archive member must export to be worth pulling.
std::unordered_set<std::string> unresolvedNames(const WasmVM::WasmModule& m) {
    std::unordered_set<std::string> exports;
    for (const auto& ex : m.exports) exports.insert(ex.name);
    std::unordered_set<std::string> need;
    for (const auto& imp : m.imports) {
        if (isRuntimeProvided(imp)) continue;
        if (!exports.count(imp.name)) need.insert(imp.name);
    }
    return need;
}

// Does this candidate module export any name the output still needs?
bool memberSatisfies(const WasmVM::WasmModule& cand,
                     const std::unordered_set<std::string>& need) {
    for (const auto& ex : cand.exports) {
        if (need.count(ex.name)) return true;
    }
    return false;
}

// M2-L4: lazy archive pulls. With every user TU already merged, repeatedly
// scan the archives and pull any member that satisfies a currently-unresolved
// import, until a full pass adds nothing. Standard Unix linker semantics:
// only the TUs actually needed end up in the binary.
void lazyPullArchives(LinkContext& ctx,
                      std::vector<std::unique_ptr<ArchiveReader>>& archives) {
    if (archives.empty()) return;

    // Track which (archive, member) pairs were pulled so we never merge twice.
    std::vector<std::vector<char>> pulled(archives.size());
    for (size_t a = 0; a < archives.size(); ++a)
        pulled[a].assign(archives[a]->memberCount(), 0);

    auto need = unresolvedNames(ctx.output);

    // #79: an executable's crt0 terminates by calling libc `exit` (so both
    // normal return from main and explicit exit() run atexit handlers through
    // one path). `exit` is therefore needed even when the user code never calls
    // it — seed the pull worklist so the defining libc member is brought in.
    if (!ctx.opts.no_stdlib) {
        bool hasMain = false;
        for (const auto& ex : ctx.output.exports) {
            if (ex.name == "main" &&
                ex.desc == WasmVM::WasmExport::DescType::func) { hasMain = true; break; }
        }
        bool exitDefined = false;
        for (const auto& ex : ctx.output.exports) {
            if (ex.name == "exit" &&
                ex.desc == WasmVM::WasmExport::DescType::func) { exitDefined = true; break; }
        }
        if (hasMain && !exitDefined) need.insert("exit");
    }

    bool progress = true;
    while (progress && !need.empty()) {
        progress = false;
        for (size_t a = 0; a < archives.size() && !need.empty(); ++a) {
            ArchiveReader& ar = *archives[a];
            for (size_t i = 0; i < ar.memberCount(); ++i) {
                if (pulled[a][i]) continue;
                const WasmVM::WasmModule* cand = ar.module(i);
                if (!cand) { ctx.error("link: " + ar.error()); return; }
                if (!memberSatisfies(*cand, need)) continue;

                std::vector<DataSegSymSite> symSites;
                if (!ar.memberDataSymRelocs(i, symSites)) {
                    ctx.error("link: " + ar.error());
                    return;
                }
                std::vector<FrameRecord> frames;   // #344
                if (!ar.memberFrames(i, frames)) {
                    ctx.error("link: " + ar.error());
                    return;
                }
                merge::mergeOne(ctx, *cand, ar.memberName(i), ar.memberRelocs(i),
                                ar.memberFuncPtrRelocs(i),
                                ar.memberDataSegRelocs(i, /*funcPtr=*/false),
                                ar.memberDataSegRelocs(i, /*funcPtr=*/true),
                                ar.memberDataAlign(i), symSites, frames);
                if (ctx.hasErrors()) return;
                for (const auto& n : ar.memberLinkOnlyExports(i))
                    ctx.linkOnlyExports.insert(n);
                pulled[a][i] = 1;
                progress = true;
                std::ostringstream ss;
                ss << "  pulled " << ar.memberName(i) << " from " << ar.path()
                   << " (" << cand->funcs.size() << " func defs)";
                ctx.note(ss.str());

                // Pulling a member adds its own unresolved imports; recompute
                // and restart the scan from the first archive (the issue's
                // fixpoint: a later member may now be needed by an earlier
                // archive).
                need = unresolvedNames(ctx.output);
                i = (size_t)-1; // ++i restarts this archive at 0
            }
        }
    }
}

// M2-L2 + M2-L4: merge each in-memory user TU into ctx.output, then lazily
// pull whichever archive members are needed to satisfy unresolved imports.
void phaseMerge(LinkContext& ctx) {
    ctx.note("phase: merge");
    if (ctx.inputs.empty()) {
        ctx.error("link: no inputs");
        return;
    }
    std::vector<std::unique_ptr<ArchiveReader>> archives;
    for (const auto& in : ctx.inputs) {
        if (auto* mm = std::get_if<LinkInput::InMemoryModule>(&in.source)) {
            merge::mergeOne(ctx, mm->module, mm->origin, mm->dataRelocs,
                            mm->funcPtrRelocs, mm->dataSegDataRelocs,
                            mm->dataSegFuncPtrRelocs, mm->dataAlign,
                            mm->dataSegSymRelocs, mm->frames);
            if (ctx.hasErrors()) return;
            ctx.linkOnlyExports.insert(mm->linkOnlyExports.begin(),
                                       mm->linkOnlyExports.end());
            std::ostringstream ss;
            ss << "  merged " << mm->origin
               << " (" << mm->module.funcs.size() << " func defs, "
               << mm->module.types.size() << " types)";
            ctx.note(ss.str());
        } else if (auto* ap = std::get_if<LinkInput::ArchivePath>(&in.source)) {
            auto ar = std::make_unique<ArchiveReader>(ap->path);
            if (!ar->ok()) {
                ctx.error("link: " + ar->error());
                return;
            }
            archives.push_back(std::move(ar));
        }
    }

    lazyPullArchives(ctx, archives);
}

// M2-L7: rewrite per-TU funcref element segments into the merged shared
// __indirect_function_table layout. Stub for L1.
void phaseIndirectTableMerge(LinkContext& ctx) {
    ctx.note("phase: indirect-table-merge (stub)");
}

// M2-L8: rebase data segments + apply each TU's reloc.CODE entries.
void phaseRelocApply(LinkContext& ctx) {
    ctx.note("phase: reloc-apply");
    reloc::applyRelocations(ctx);
}

// M2-L6: synthesize crt0 — drop env.__* imports, replace with local defs
// at the same index positions, prepend sys_proc imports (shifting func
// indices by +4), and emit the start wrapper.
void phaseCrt0(LinkContext& ctx) {
    ctx.note("phase: crt0-synth");
    crt0::synthesize(ctx);
}

// #220: fill the reloc.DATASYM sites with the addresses of the objects they
// name, now that every input (archive members included) is merged and its data
// rebased; report an object no input defines.
void phaseDataSymbols(LinkContext& ctx) {
    ctx.note("phase: data-symbols");
    merge::applyDataSymbols(ctx);
}

// M2-L3: resolve cross-module imports against the merged + crt0 exports.
void phaseResolveImports(LinkContext& ctx) {
    ctx.note("phase: import-resolution");
    resolve::resolveImports(ctx);
}

// #220: before crt0, drop unreferenced global imports and report the
// remaining non-runtime ones as undefined references.
void phaseCheckGlobalImports(LinkContext& ctx) {
    ctx.note("phase: check-global-imports");
    resolve::checkGlobalImportsBeforeCrt0(ctx);
}

// #152: drop the symbol-table exports so the final module exports only its
// interface. After crt0, which finds `main` / `exit` by export name.
void phaseStripLinkOnlyExports(LinkContext& ctx) {
    ctx.note("phase: strip-link-only-exports");
    resolve::stripLinkOnlyExports(ctx);
}

// #339: build the output's name section. An import is named by its import
// name; a defined function, global, tag or data segment by the name its input
// gave it (ctx.definedNames), else by its first export -- crt0's stack-grow
// helper, for instance; memories, all of which crt0 defines, like the imports
// they replace (`__linear_memory`, `__stack_memory`, `__memory_N`). The start
// wrapper has no such name and gets none.
//
// After crt0, the last phase that adds defined items in the middle of an index
// space, and before phaseStripLinkOnlyExports, which removes exports this
// reads; before phaseOptimize, which renumbers the names with the module.
void phaseNames(LinkContext& ctx) {
    ctx.note("phase: names");
    WasmVM::WasmModule& m = ctx.output;
    const auto& dn = ctx.definedNames;
    if (dn.funcs.size() > m.funcs.size() || dn.locals.size() > m.funcs.size() ||
        dn.globals.size() > m.globals.size() || dn.tags.size() > m.tags.size() ||
        dn.datas.size() > m.datas.size()) {
        ctx.error("internal error: the linker's name records are out of step with the module");
        return;
    }
    WasmVM::WasmNames names;
    WasmVM::index_t funcs = 0, globals = 0, mems = 0, tags = 0;
    for (const auto& imp : m.imports) {
        if (std::holds_alternative<WasmVM::index_t>(imp.desc)) names.funcs[funcs++] = imp.name;
        else if (std::holds_alternative<WasmVM::GlobalType>(imp.desc)) names.globals[globals++] = imp.name;
        else if (std::holds_alternative<WasmVM::MemType>(imp.desc)) names.mems[mems++] = imp.name;
        else if (std::holds_alternative<WasmVM::TagType>(imp.desc)) names.tags[tags++] = imp.name;
    }
    auto exportName = [&](WasmVM::WasmExport::DescType kind, WasmVM::index_t index)
        -> std::optional<std::string> {
        for (const auto& ex : m.exports)
            if (ex.desc == kind && ex.index == index) return ex.name;
        return std::nullopt;
    };
    auto name = [&](const std::vector<std::optional<std::string>>& recorded, size_t pos,
                    WasmVM::WasmExport::DescType kind, WasmVM::index_t index) {
        if (pos < recorded.size() && recorded[pos]) return recorded[pos];
        return exportName(kind, index);
    };
    using Kind = WasmVM::WasmExport::DescType;
    for (size_t i = 0; i < m.funcs.size(); ++i) {
        const WasmVM::index_t idx = funcs + (WasmVM::index_t)i;
        if (auto n = name(dn.funcs, i, Kind::func, idx)) names.funcs[idx] = *n;
        if (i < dn.locals.size() && !dn.locals[i].empty()) names.locals[idx] = dn.locals[i];
    }
    for (size_t i = 0; i < m.globals.size(); ++i) {
        const WasmVM::index_t idx = globals + (WasmVM::index_t)i;
        if (auto n = name(dn.globals, i, Kind::global, idx)) names.globals[idx] = *n;
    }
    for (size_t i = 0; i < m.mems.size(); ++i) {
        const WasmVM::index_t idx = mems + (WasmVM::index_t)i;
        names.mems[idx] = idx == 0 ? "__linear_memory"
                        : idx == 1 ? "__stack_memory"
                        : "__memory_" + std::to_string(idx);
    }
    for (size_t i = 0; i < m.tags.size(); ++i) {
        const WasmVM::index_t idx = tags + (WasmVM::index_t)i;
        if (auto n = name(dn.tags, i, Kind::tag, idx)) names.tags[idx] = *n;
    }
    for (size_t i = 0; i < dn.datas.size(); ++i)
        if (dn.datas[i]) names.datas[(WasmVM::index_t)i] = *dn.datas[i];
    m.names = std::move(names);
}

// optimizations#5: the wasm optimizer (third_party/optimizations) on the
// merged output, in the slot wvmcc's own DCE used to have. Its size pipeline
// includes dead-functions and dead-tags, which keep that DCE's rules; with
// exports_are_roots = false an executable roots only its start function, as
// before. -O0 (opts.opt_level == O0) runs nothing, DCE included.
//
// Before phasePruneImports, which drops the imports the removed functions were
// the only users of, and before phaseMapOutput, which must describe the final
// module.
void phaseOptimize(LinkContext& ctx) {
    if (ctx.opts.opt_level == WasmVM::Opt::Level::O0) return;
    ctx.note("phase: optimize");

    WasmVM::Opt::Options options;
    options.level = ctx.opts.opt_level;
    options.exports_are_roots = false;
    // optimizations#13: mem[1] is the shadow stack; crt0 defined
    // __stack_pointer as global 0 (no global import is left by then, #220).
    // wvmcc#344: with the frames each input carried (wvmcc.frames, or the
    // in-memory TU), at the positions mergeOne gave their functions. Each is
    // checked as declareShadowStack checks a TU's own: a frame-pointer local
    // of type i64 that the function has (not a parameter), objects inside the
    // frame size; and no two frames of one function share a frame pointer. A frame that does not fit is an error naming its input; the
    // optimizer would refuse the whole declaration.
    if (ctx.output.mems.size() >= 2) {
        WasmVM::Opt::MemoryDeclaration stack;
        stack.level = WasmVM::Opt::MemoryLevel::shadow_stack;
        stack.stack_pointer = 0;
        // wvmcc#340: mem[1] never exceeds 2^60 bytes. Only __wvmcc_stack_grow grows
        // it (__builtin_wvmcc_memory_grow refuses memory 1), and it traps rather
        // than take the stack past 2^60 (#298), the first offset a tagged pointer
        // cannot name. So a frame address's tag bits are known to the optimizer.
        stack.address_bound = std::uint64_t(1) << 60;
        for (const auto& [func, entries] : ctx.frames) {
          std::vector<size_t> framePointers;   // of this function's frames so far
          for (const auto& entry : entries) {
            const FrameRecord& fr = entry.frame;
            const std::string which = entry.origin + ": the wvmcc.frames entry of defined function " +
                                      std::to_string(fr.func);
            if (func >= ctx.output.funcs.size()) {
                ctx.error(which + " names no function");
                return;
            }
            const WasmVM::WasmFunc& f = ctx.output.funcs[func];
            const auto& params = ctx.output.types.at(f.typeidx).func().params;
            const size_t fp = fr.framePointer;
            if (fp < params.size() || fp >= params.size() + f.locals.size() ||
                f.locals[fp - params.size()].kind != WasmVM::ValueType::i64) {
                ctx.error(which + " names a frame pointer that is not an i64 local of it");
                return;
            }
            if (std::find(framePointers.begin(), framePointers.end(), fp) != framePointers.end()) {
                ctx.error(which + " names a frame pointer another of its frames names");
                return;
            }
            framePointers.push_back(fp);
            WasmVM::Opt::FunctionFrame out;
            out.frame_pointer = static_cast<WasmVM::index_t>(fp);
            out.size = fr.frameSize;
            for (const auto& [offset, size] : fr.objects) {
                if (size == 0) continue;   // no bytes to keep, as in declareShadowStack
                if (offset > fr.frameSize || size > fr.frameSize - offset) {
                    ctx.error(which + " has an object outside its frame");
                    return;
                }
                out.objects.push_back({offset, size});
            }
            stack.frames[func].push_back(std::move(out));
          }
        }
        options.optimizable_memories[1] = std::move(stack);
    }
    const WasmVM::Opt::Result result = WasmVM::Opt::optimize(ctx.output, options);

    for (const auto& stat : result.stats) {
        std::ostringstream ss;
        ss << "  " << stat.pass << ": ";
        if (stat.items_before != stat.items_after) {
            ss << stat.items_before << " → " << stat.items_after;
        } else {
            ss << (stat.changed ? "changed" : "unchanged");
        }
        if (stat.skipped_functions != 0) {
            ss << " (" << stat.skipped_functions << " functions skipped)";
        }
        ctx.note(ss.str());
    }

    if (!result.ok) {
        // The optimizer leaves a module that validates, but a rolled-back
        // pass is a bug in it and an input that does not validate is a bug
        // here, so neither is passed off as a successful link.
        if (result.failed_pass.empty()) {
            ctx.error("internal error: the linked module does not validate "
                      "before optimization: " + result.message);
        } else {
            ctx.error("internal error: optimizer pass '" + result.failed_pass +
                      "' produced an invalid module and was rolled back: " +
                      result.message);
        }
    }
}

// Drop unreferenced, non-contract imports before diagnostics: a
// declared-but-unused `extern` (C 6.9p5) needs no definition, so an unresolved
// import that nothing references must be removed, not reported.
void phasePruneImports(LinkContext& ctx) {
    ctx.note("phase: prune-imports");
    // #339: pruning removes imports, which moves every defined function,
    // global and tag down. Their names are taken off by position among the
    // defined items first and put back after; imports keep their import names.
    WasmVM::WasmModule& m = ctx.output;
    struct Space {
        WasmVM::index_t imports = 0;
        std::map<WasmVM::index_t, std::string> defined;
    };
    auto countImports = [&](auto tag) {
        using Desc = typename decltype(tag)::type;
        WasmVM::index_t n = 0;
        for (const auto& imp : m.imports)
            if (std::holds_alternative<Desc>(imp.desc)) ++n;
        return n;
    };
    auto split = [](std::map<WasmVM::index_t, std::string>& names, WasmVM::index_t imports) {
        std::map<WasmVM::index_t, std::string> defined;
        for (auto& [idx, n] : names)
            if (idx >= imports) defined.emplace(idx - imports, std::move(n));
        names.clear();
        return defined;
    };
    const WasmVM::index_t funcsBefore = countImports(std::type_identity<WasmVM::index_t>{});
    auto funcsDefined = split(m.names.funcs, funcsBefore);
    auto globalsDefined = split(m.names.globals, countImports(std::type_identity<WasmVM::GlobalType>{}));
    auto tagsDefined = split(m.names.tags, countImports(std::type_identity<WasmVM::TagType>{}));
    std::map<WasmVM::index_t, std::map<WasmVM::index_t, std::string>> localsDefined;
    for (auto& [idx, l] : m.names.locals)
        if (idx >= funcsBefore) localsDefined.emplace(idx - funcsBefore, std::move(l));
    m.names.locals.clear();

    resolve::pruneUnreferencedImports(ctx);

    WasmVM::index_t funcs = 0, globals = 0, tags = 0;
    for (const auto& imp : m.imports) {
        if (std::holds_alternative<WasmVM::index_t>(imp.desc)) m.names.funcs[funcs++] = imp.name;
        else if (std::holds_alternative<WasmVM::GlobalType>(imp.desc)) m.names.globals[globals++] = imp.name;
        else if (std::holds_alternative<WasmVM::TagType>(imp.desc)) m.names.tags[tags++] = imp.name;
    }
    for (auto& [d, n] : funcsDefined) m.names.funcs[funcs + d] = std::move(n);
    for (auto& [d, l] : localsDefined) m.names.locals[funcs + d] = std::move(l);
    for (auto& [d, n] : globalsDefined) m.names.globals[globals + d] = std::move(n);
    for (auto& [d, n] : tagsDefined) m.names.tags[tags + d] = std::move(n);
}

// M2-L9: report unresolved imports outside the host-runtime allow-list.
void phaseDiagnostics(LinkContext& ctx) {
    ctx.note("phase: diagnostics");
    diag::emitUnresolvedDiagnostics(ctx);
}

// M2-L10: write --map=<path> output.
void phaseMapOutput(LinkContext& ctx) {
    if (ctx.opts.map_path.empty()) return;
    ctx.note("phase: map-output");
    map::writeMap(ctx);
}

} // namespace

LinkResult link(std::vector<LinkInput> inputs, const LinkOptions& opts) {
    LinkContext ctx;
    ctx.opts = opts;
    ctx.inputs = std::move(inputs);

    ctx.note("wvmcc link: starting (" + std::to_string(ctx.inputs.size()) + " input(s))");

    phaseMerge(ctx);
    if (!ctx.hasErrors()) {
        phaseIndirectTableMerge(ctx);
        phaseRelocApply(ctx);
        phaseDataSymbols(ctx);
        // Resolve cross-module imports BEFORE crt0. This drops every resolvable
        // function/global import (puts→puts, errno→errno, …) so that by the
        // time crt0 runs, the only remaining global imports are the runtime
        // state it replaces (env.__stack_pointer / env.__heap_base) — letting
        // crt0 substitute them at global indices 0/1 without disturbing the
        // index space that function bodies reference.
        // #300: define the shadow-stack grow helper first, so resolution
        // points every TU's env.__wvmcc_stack_grow import at it.
        crt0::synthesizeStackGrow(ctx);
        phaseResolveImports(ctx);
        // #220: crt0 assumes the runtime state is the only global import left.
        phaseCheckGlobalImports(ctx);
        phaseCrt0(ctx);
        phaseNames(ctx);   // #339
        phaseStripLinkOnlyExports(ctx);
        phaseOptimize(ctx);
        phasePruneImports(ctx);
        phaseDiagnostics(ctx);
        phaseMapOutput(ctx);
    }

    LinkResult r;
    r.module = std::move(ctx.output);
    for (const auto& in : ctx.inputs) {
        if (const auto* mm = std::get_if<LinkInput::InMemoryModule>(&in.source)) {
            r.signatures.insert(r.signatures.end(), mm->signatures.begin(), mm->signatures.end());
        }
    }
    r.ok = !ctx.hasErrors();
    r.log = std::move(ctx.log);
    // Diagnostics live on ctx — propagate via a side channel. For L1 we
    // surface them via the log; the driver renders both. M2-L9 swaps in
    // proper Diagnostic formatting.
    for (const auto& d : ctx.diagnostics) {
        std::string sev = (d.severity == wvmcc::Diagnostic::Severity::Error)
                              ? "error"
                              : "warning";
        r.log.push_back(sev + ": " + d.message);
    }
    return r;
}

} // namespace wvmcc::link
