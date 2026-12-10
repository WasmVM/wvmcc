#pragma once

#include "ModuleCodegen.hpp"

#include <optional>
#include <string>

#include <WasmVM.hpp>
#include <WasmVM/opt.hpp>

namespace wvmcc::codegen {

// optimizations#6: run the wasm optimizer on a `-c` object, keeping its
// relocations (docs/object-format.md and RelocSection.hpp) pointing at what
// they name. The relocations go to the optimizer as sites; the ones it keeps
// come back into `cg`, which writes them after module_encode, and the names
// `-v` prints for functions follow the functions.
//
// Exports are roots (every non-static function is exported in a linkable
// TU), so only static functions nothing reaches are removed.
//
// Returns nullopt on success. Otherwise why not -- the optimizer rolled a pass
// back, the module did not validate, or a relocation does not sit where it
// must (checkRelocationSites) -- and the caller reports an internal error and
// writes no object.
// `level` is the optimizer's level (optimizations#10); the caller does not
// call this at O0.
std::optional<std::string> optimizeObject(WasmVM::WasmModule& module, ModuleCodegen& cg,
                                          WasmVM::Opt::Level level);

// optimizations#13: declare mem[1], the shadow stack, to the optimizer at
// level B (MemoryLevel::shadow_stack) with __stack_pointer and every frame
// `cg` laid out, in `options`. What that promises is wvmcc's ABI: the stack
// grows upward from __stack_pointer, a function's frame is
// [fp, fp + frameSize) with fp written once by its prologue, and the prologue
// makes mem[1] reach the new stack pointer first (codegen.md, #300).
//
// Checks first that each frame names a frame-pointer local of type i64 that
// the function has, and that its objects lie inside its frame size. nullopt
// on success; otherwise why not, and the caller reports an internal error.
std::optional<std::string> declareShadowStack(const WasmVM::WasmModule& module,
                                              const ModuleCodegen& cg,
                                              WasmVM::Opt::Options& options);

// Whether every relocation `cg` holds sits where the linker will look for it:
// a code relocation on an i64.const of `module`, a data relocation's 8 bytes
// inside its segment. nullopt if so, otherwise the first one that does not.
// The linker skips such a site silently, so this is the last place a stale
// relocation can be caught.
std::optional<std::string> checkRelocationSites(const WasmVM::WasmModule& module,
                                                const ModuleCodegen& cg);

} // namespace wvmcc::codegen
