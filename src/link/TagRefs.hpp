// Where a tag index appears in a module — the one definition of it.
#pragma once

#include <WasmVM.hpp>
#include <variant>

namespace wvmcc::link {

// A tag is named from exactly three places: a `throw`, the `catch` and
// `catch_ref` clauses of a `try_table`, and a tag export. (`catch_all` and
// `catch_all_ref` carry no tag, and `throw_ref` takes its exception off the
// stack.) Four phases have to agree on that list — merging, index shifting,
// symbol resolution and dead-code elimination — and a phase that misses one
// produces a module that still validates while throwing the wrong exception.
// So the list lives here, once.
//
// `visit` is called with each tag index in turn: as `index_t&` for a mutable
// module, so a caller can rewrite it, and as `const index_t&` otherwise.
template <typename Module, typename Visit>
void forEachTagRef(Module& module, Visit&& visit) {
    namespace Op = WasmVM::Opcode;
    using TryTab = WasmVM::WasmInstr::TryTab;
    using OneIdx = WasmVM::WasmInstr::OneIdx;
    using Entry = WasmVM::Instr::TryCatchEntry;

    for (auto& func : module.funcs) {
        for (auto& instr : func.body) {
            if (instr.opcode == Op::Throw) {
                if (auto* one = std::get_if<OneIdx>(&instr.imm)) {
                    visit(one->index);
                }
            } else if (instr.opcode == Op::Try_table) {
                if (auto* tab = std::get_if<TryTab>(&instr.imm)) {
                    for (auto& clause : tab->catches) {
                        if (clause.kind == Entry::Catch ||
                            clause.kind == Entry::CatchRef) {
                            visit(clause.tag_idx);
                        }
                    }
                }
            }
        }
    }
    for (auto& exp : module.exports) {
        if (exp.desc == WasmVM::WasmExport::DescType::tag) {
            visit(exp.index);
        }
    }
}

} // namespace wvmcc::link
