#pragma once

#include "Linker.hpp"
#include "../common.hpp"
#include <WasmVM.hpp>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace wvmcc::link {

// Per-link mutable state. Each phase reads/mutates this and the output
// module. Subsequent issues (M2-L2..L10) add fields here as needed.
struct LinkContext {
    LinkOptions opts;

    // Inputs in command-line order, already canonicalized: each archive has
    // been resolved on disk; in-memory modules carry their origin string.
    std::vector<LinkInput> inputs;

    // The module under construction. Phases append to it and rewrite it
    // in place.
    WasmVM::WasmModule output;

    // #152: link-only export names of every input merged so far (user TUs and
    // pulled archive members). Resolution needs them; the final module doesn't.
    std::unordered_set<std::string> linkOnlyExports;

    // #220: reloc.DATASYM sites of every merged input, with the data segment
    // index translated to ctx.output.datas; filled by mergeOne, applied by
    // merge::applyDataSymbols once all inputs are merged.
    struct DataSymFixup {
        size_t dataIdx;
        uint32_t byteOffset;
        std::string name;
    };
    std::vector<DataSymFixup> dataSymFixups;

    // #339: the name-section names of the output's defined functions (and
    // their locals), globals, tags and data segments, by position in
    // output.funcs / globals / tags / datas -- imports not counted, since an
    // import is named by its import name. The positions of defined items do
    // not move when imports are added, resolved or pruned, so these stay in
    // step with no renumbering until the name section is built (Linker.cpp,
    // phaseNames). mergeOne fills them from each input's own name section;
    // crt0 names the globals it inserts. A missing entry or nullopt: no name.
    struct DefinedNames {
        std::vector<std::optional<std::string>> funcs, globals, tags, datas;
        std::vector<std::map<WasmVM::index_t, std::string>> locals; // by defined function
    };
    DefinedNames definedNames;

    // wvmcc#344: the shadow-stack frames of the output's defined functions
    // (several for a function whose input listed several), by
    // position in output.funcs (imports not counted; those positions do not
    // move until the optimizer runs, as for definedNames), with the input
    // they came from for diagnostics. mergeOne fills them; phaseOptimize
    // checks them and declares them to the optimizer.
    struct OutputFrame {
        FrameRecord frame;
        std::string origin;
    };
    std::map<WasmVM::index_t, std::vector<OutputFrame>> frames;

    // Diagnostics collected across phases. The driver flushes them.
    std::vector<wvmcc::Diagnostic> diagnostics;

    // Verbose log lines (printed if opts.verbose).
    std::vector<std::string> log;

    void note(std::string msg) { log.push_back(std::move(msg)); }

    void error(std::string msg) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = std::move(msg);
        diagnostics.push_back(std::move(d));
    }

    bool hasErrors() const {
        for (const auto& d : diagnostics) {
            if (d.severity == wvmcc::Diagnostic::Severity::Error) return true;
        }
        return false;
    }
};

} // namespace wvmcc::link
