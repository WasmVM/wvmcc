`v1.1.0`
# v1.1.0 — Optimization, VLAs, setjmp/longjmp, and a stricter front end

wvmcc compiles C17 straight to a WasmVM `WasmModule` — preprocessing, parsing, semantic
analysis, code generation, optimization and linking in one binary.

Highlights:

- **License**: now BSD 3-Clause (was LGPL-3.0).
- **Optimization levels**: `-O0`, `-Os` and `-O2` (the default). AST passes fold constants
  and remove dead branches, unreachable code and unused static functions; a wasm-level
  optimizer runs on `-c` objects and linked modules and replaces the old linker DCE.
- **Language**: block-scope VLAs (multi-dimensional, pointers to VLAs, variably modified
  parameters), `setjmp`/`longjmp`, structs passed and returned by value (also through function
  pointers), general `goto` including into a `switch` body, nested designators and brace
  elision, `_Alignas` honoured at run time, `u`/`U`/`L` character constants and strings.
- **Diagnostics**: C17 constraint violations are caught in semantic analysis and reported at
  the offending token; unknown command-line options are errors.
- **Driver and linker**: `-D`/`-U`, `-v` (instruction counts and module size),
  `--import-module`; the wasm name section is written by default (`-s` / `--strip-names` to
  omit it); a `wvmcc.signatures` section carries the C types of functions marked
  `__attribute__((wvmcc_signature))`; cross-TU data address constants.
- **Runtime**: `malloc` grows memory and fails with `NULL`/`ENOMEM`; the shadow stack grows on
  demand; `float` and `long double` forms of the `<math.h>` functions.
- **Conformance**: 1374 tests against ISO/IEC 9899:2017; all 1350 `status-supported` rows pass.

See `CHANGELOG.md` for the full list.

Quick start:

```sh
wvmcc hello.c -o hello.wasm && wasmvm hello.wasm
```

**WasmVM compatibility**: requires WasmVM v1.7 or newer; the release pipeline builds and
smoke-tests it against WasmVM v1.7 (the `.deb` depends on `wasmvm (>= 1.7)`; install it from the WasmVM releases
page).
