#pragma once

#include <WasmVM.hpp>

#include <optional>

namespace wvmcc::codegen::startwrapper {

// #300: the shadow stack (mem[1]) holds C call frames AND the crt0-built
// argv[] block. It grows upward from 0: `__stack_pointer` starts at 0, mem[1]
// starts at one page, and every place that raises SP first makes mem[1] reach
// the new SP, calling the grow helper below when it does not. Both the
// freestanding compiler (ModuleCodegen) and the linker (Crt0Synth) use these.
constexpr uint64_t kWasmPageSize = 65536;

// The grow helper, `(i64 end) -> ()`: grows mem[`memidx`] by exactly the pages
// needed to hold byte address `end` (an untagged mem[1] address), or traps
// (`unreachable`) when it cannot. A linkable TU imports it under this name
// from `env`; the linker defines it, and a freestanding module defines it
// itself.
constexpr const char* kStackGrowName = "__wvmcc_stack_grow";
// #298: the helper traps when `end` is past this, 2^60, the first offset a
// tagged pointer cannot name. So SP stays below it, and with VLAs capped at the
// same size, SP + n cannot wrap. Mirrors FunctionCodegen::kStackLimit.
constexpr uint64_t kStackLimit = (uint64_t)1 << 60;
WasmVM::WasmFunc makeStackGrowFunc(WasmVM::WasmModule& module, WasmVM::index_t memidx);

// #98: high-nibble tag marking an i64 pointer value as referring to mem[1] (the
// shadow stack). Mirrors FunctionCodegen::kMemidxShift — argv pointers handed to
// `main` must carry this tag so user-code deref dispatches to mem[1], and the
// tag-aware sysenv host (get_mem) writes argv strings into mem[1].
constexpr int64_t kMem1PtrTag = (int64_t)1 << 60;

// Indices of the four sys_proc imports (in `module.imports` order = function
// index space, since imports occupy the low end of the index space).
struct SysProcImports {
    WasmVM::index_t argc;     // ()       -> i32
    WasmVM::index_t argvLen;  // (i32)    -> i32
    WasmVM::index_t argv;     // (i32, i64, i64) -> i32
    WasmVM::index_t exit;     // (i32)    -> ()
};

// Append the four sys_proc imports to `module`. Increments `nextFuncIndex`
// past them. Returns the four allocated function indices.
//
// Caller must ensure no user functions have been registered yet — the
// sys_proc imports must occupy a contiguous low range of the function
// index space.
SysProcImports injectSysProcImports(WasmVM::WasmModule& module,
                                    int& nextFuncIndex);

// Build and append a `start`-section wrapper to `module`. The wrapper:
//   * if mainHasArgv: builds argc / argv[] on the shadow stack, then calls
//     `main(argc, argv)` and forwards the i32 result to sys_proc.exit.
//   * else: calls `main()` and forwards the i32 result to sys_proc.exit.
//
// Also exports `main` as a function. Mutates module.funcs, module.start,
// module.exports.
//
// `mainFuncIdx` is the final index of `main` in the function index space
// (linker callers may renumber it during merging — pass the post-merge
// index).
//
// `libcExitIdx`, when set, is the function index of libc's `_Noreturn void
// exit(int)`. The wrapper then terminates by calling it with main's result, so
// returning from main runs the same atexit-handler path as an explicit exit()
// (#79) — including stdio's self-registered flush. When unset, the wrapper
// falls back to the optional `atExitFlushIdx` cleanup plus sys_proc.exit.
//
// `atExitFlushIdx`, when set (and `libcExitIdx` is not), is the function index
// of a `() -> ()` cleanup (libc's `__stdio_exit`) called after `main` returns
// and before sys_proc.exit, so buffered stdio is flushed on normal termination.
void emitStartWrapper(WasmVM::WasmModule& module,
                      const SysProcImports& sysProc,
                      WasmVM::index_t mainFuncIdx,
                      bool mainHasArgv,
                      WasmVM::index_t stackGrowIdx,
                      std::optional<WasmVM::index_t> atExitFlushIdx = std::nullopt,
                      std::optional<WasmVM::index_t> libcExitIdx = std::nullopt);

} // namespace wvmcc::codegen::startwrapper
