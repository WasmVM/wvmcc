#pragma once

#include "ModuleCodegen.hpp"
#include <ostream>
#include <vector>

namespace wvmcc::codegen {

// Append a `linking` custom section and a `reloc.CODE` custom section to
// the encoded wasm binary, using the relocations and data symbols collected
// during ModuleCodegen.
//
// Format (LEB128-encoded unless noted; subset of the LLVM wasm object
// convention — instruction-index offsets, not byte offsets, until the
// linker's encoder lands and we can compute the latter):
//
//   linking:
//     version : u32           = 2 (LLVM convention)
//     count   : u32           = number of data symbols
//     symbols : { u32 addr ; u32 name_len ; bytes name }[count]
//
//   reloc.CODE:
//     section_index : u32     = 0 (only one code section)
//     count         : u32     = number of relocations
//     entries :
//       func_idx   : u32      (index into module.funcs)
//       instr_idx  : u32      (index into that function's body)
//       symbol_idx : u32      (index into linking.symbols)
//       addend     : i64 (signed LEB)
//
// Caller writes these AFTER WasmVM::module_encode() so the resulting file
// has a valid base module followed by the custom sections.
void appendRelocSections(std::ostream& os, const ModuleCodegen& cg);

// #152: append a `wvmcc.link-only-exports` custom section naming the exports
// that exist only for symbol resolution (ModuleCodegen::getLinkOnlyExports).
// The linker drops those exports from the final module. Omitted when the list
// is empty; an absent section means "every export is interface".
//
//   wvmcc.link-only-exports:
//     count : u32
//     names : { u32 name_len ; bytes name }[count]
void appendLinkOnlyExportsSection(std::ostream& os, const ModuleCodegen& cg);

// #169: append a `wvmcc.data-align` custom section giving the largest alignment
// of any object in this TU's static data, so the linker moves the TU's data by
// a multiple of it. Written only when that alignment is above 8; an absent
// section means 8, which the linker's rebase already keeps.
//
//   wvmcc.data-align:
//     max_align : u32       (a power of two, > 8)
void appendDataAlignSection(std::ostream& os, const ModuleCodegen& cg);

// wvmcc#344: append a `wvmcc.frames` custom section listing each function's
// shadow-stack frames, one entry per frame (ModuleCodegen::getFrames(), as the
// optimizer left them; a function with several frames repeats its index),
// so the linker can declare them for the optimizer run on the linked module.
// Omitted when no function has a frame; an absent section means no frames.
// Layout: docs/object-format.md.
//
//   wvmcc.frames:
//     version : u32            = 1
//     count   : u32            = number of entries
//     entries : { u32 func_index ; u32 frame_pointer ; u64 frame_size ;
//                 u32 object_count ; { u64 offset ; u64 size }[object_count] }[count]
void appendFramesSection(std::ostream& os, const ModuleCodegen& cg);

// Append a `wvmcc.signatures` custom section describing, in C
// terms, the functions marked __attribute__((wvmcc_signature)) -- written to
// objects, freestanding modules and linked modules alike, so a binding
// generator reads it from whichever it is given. Omitted when `records` is
// empty. Layout and the signature grammar: docs/object-format.md.
//
//   wvmcc.signatures:
//     version : u32            = 1
//     count   : u32
//     entries : { u8 kind ; u32 name_len ; bytes name ;
//                 u32 sig_len ; bytes signature }[count]
void appendSignaturesSection(std::ostream& os,
                             const std::vector<wvmcc::link::SignatureRecord>& records);

} // namespace wvmcc::codegen
