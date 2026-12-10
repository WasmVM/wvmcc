#pragma once

#include "LinkContext.hpp"
#include "Linker.hpp"
#include <WasmVM.hpp>

namespace wvmcc::link::merge {

// Per-input remap tables (input-index → output-index). Built as we merge
// each input module into ctx.output and applied to the input's instruction
// bodies as they're appended.
struct Remap {
    std::vector<WasmVM::index_t> type;
    std::vector<WasmVM::index_t> func;
    std::vector<WasmVM::index_t> global;
    std::vector<WasmVM::index_t> mem;
    std::vector<WasmVM::index_t> table;
    // Tags have their own index space, imports first then definitions, exactly
    // like funcs and globals. `throw` and every `catch` / `catch_ref` clause of
    // a `try_table` name a tag through it.
    std::vector<WasmVM::index_t> tag;
};

// Append all of `in`'s contents to ctx.output, deduping imports / types and
// remapping every cross-reference. Records diagnostics on ctx on failure.
// `origin` is used in diagnostics. `dataRelocs` are the input's data-pointer
// sites (M2-L8): when `in`'s data segments are rebased to avoid colliding with
// previously-merged TUs, the `i64.const`s at these sites are shifted to match.
// `dataAlign` (#169) is the largest alignment of any object in `in`'s data, from
// its `wvmcc.data-align` section (8 when absent); the shift is a multiple of it.
void mergeOne(LinkContext& ctx, const WasmVM::WasmModule& in,
              const std::string& origin,
              const std::vector<DataPtrSite>& dataRelocs = {},
              const std::vector<DataPtrSite>& funcPtrRelocs = {},
              const std::vector<DataSegPtrSite>& dataSegDataRelocs = {},
              const std::vector<DataSegPtrSite>& dataSegFuncPtrRelocs = {},
              uint64_t dataAlign = 8,
              const std::vector<DataSegSymSite>& dataSegSymRelocs = {},
              const std::vector<FrameRecord>& frames = {});

// #220: after every input is merged, add to each reloc.DATASYM site the final
// address of the object it names (the defining input's address-global export).
// An object no input defines is reported as an undefined reference.
void applyDataSymbols(LinkContext& ctx);

// Rewrite indices in a single instruction per `r`. Visible for unit tests.
void remapInstr(WasmVM::WasmInstr& instr, const Remap& r);

} // namespace wvmcc::link::merge
