# Changelog

版本紀錄依專案 wiki 的發佈流程維護；日期於發佈 MR 時標上。
Maintained per the release runbook in the project wiki; dates are stamped in the release MR.

## v1.1.0 — 2026-12-09

wasm 層最佳化器、區塊範圍 VLA、`setjmp`/`longjmp`，以及數百項正確性與診斷修正。
A wasm-level optimizer, block-scope VLAs, `setjmp`/`longjmp`, and several hundred correctness
and diagnostic fixes.

- **授權 License** — 由 LGPL-3.0 改為 BSD 3-Clause。Relicensed from LGPL-3.0 to BSD 3-Clause.
- **最佳化 Optimization** — 新增 `-O0`、`-Os`、`-O2`（預設 `-O2`，可由
  `WVMCC_DEFAULT_OPT_LEVEL` 改變）。AST 層有常數折疊、死分支與不可達程式碼消除、未使用
  static 函式移除；wasm 層最佳化器（`third_party/optimizations` 子模組）取代原本的連結器
  DCE，同時處理 `-c` 物件與連結後的模組。
  `-O0`, `-Os` and `-O2` (default `-O2`, set by `WVMCC_DEFAULT_OPT_LEVEL`). AST passes:
  constant folding, dead-branch and unreachable-code elimination, unused static function
  removal. A wasm-level optimizer (the `third_party/optimizations` submodule) replaces the
  linker's DCE and runs on `-c` objects and linked modules alike.
- **語言 Language** — 區塊範圍 VLA（多維、指向 VLA 的指標、可變修改型別參數；不再定義
  `__STDC_NO_VLA__`）、`setjmp`/`longjmp`、結構以值傳遞與回傳（含經由函式指標呼叫）、
  一般 `goto`（含跳入 `switch` 主體）、巢狀指定子與大括號省略、`_Alignas` 於執行期生效、
  `u`/`U`/`L` 字元常數與字串字面值。
  Block-scope VLAs (multi-dimensional, pointers to VLAs, variably modified parameters;
  `__STDC_NO_VLA__` is no longer defined), `setjmp`/`longjmp`, structs passed and returned by
  value (also through function pointers), general `goto` including into a `switch` body,
  nested designators and brace elision, `_Alignas` honoured at run time, `u`/`U`/`L`
  character constants and string literals.
- **診斷 Diagnostics** — C17 的限制條件違反改在語意分析階段回報（程式碼產生器只剩執行期與
  wasm 上限的錯誤），位置與訊息對齊一般主機編譯器；未知選項為錯誤。
  C17 constraint violations are reported in semantic analysis (codegen keeps only run-time
  and wasm-limit errors), at host-compiler positions and wording; unknown options are errors.
- **驅動程式與連結器 Driver and linker** — `-D`/`-U`、`-v`（指令數與模組大小）、
  `--import-module`、`-nostdlib` 略過行程 ABI 但保留記憶體；預設寫入 wasm name section（`-s` /
  `--strip-names` 省略）；`wvmcc.signatures` section 記錄標註函式的 C 型別；跨 TU 的
  資料位址常數（`reloc.DATASYM`）；多 TU 模組只匯出其介面。
  `-D`/`-U`, `-v` (instruction counts and module size), `--import-module`, `-nostdlib` skips
  the process ABI but keeps the memories; the wasm name section is written by default (`-s` / `--strip-names`
  to omit it); a `wvmcc.signatures` section carries C types of marked functions;
  cross-TU data address constants (`reloc.DATASYM`); a multi-TU module exports only its
  interface.
- **執行期 Runtime** — `malloc` 會擴充 mem[0]，失敗時回傳 `NULL`/`ENOMEM`；shadow stack
  依需求向上成長；`<math.h>` 的 `float`/`long double` 版本；`<stdint.h>`、`<stddef.h>`
  補齊。`malloc` grows mem[0] and fails with `NULL`/`ENOMEM`; the shadow stack grows on
  demand; `float`/`long double` `<math.h>` forms; `<stdint.h>` and `<stddef.h>` completed.
- **一致性 Conformance** — 1374 條標準測試，`status-supported` 1350/1350 全綠；
  其餘為 deferred 3、partial 1、by-design 20。
  1374 standard tests, status-supported 1350/1350 green; the rest are 3 deferred, 1 partial,
  20 by-design.
- **相依 Dependencies** — 需要 WasmVM v1.7 以上（name section 與最佳化器）。
  Requires WasmVM v1.7 or newer (the name section and the optimizer).

## v1.0.0 — 2026-07-22

首個正式發佈：完整的 C17 → WasmVM 工具鏈。
First release: the complete C17 → WasmVM toolchain.

- **編譯管線 Pipeline** — 前處理（C17 轉譯階段 1–7）、手寫遞迴下降剖析器、語意分析、
  直接產生 `WasmModule` 的程式碼產生器（wasm64、LP64、雙記憶體模型與標記指標）。
  Preprocessor (translation phases 1–7), hand-written recursive-descent parser, semantic
  analysis, and direct-to-`WasmModule` codegen (wasm64, LP64, dual-memory model with tagged
  pointers).
- **整合式連結器 Integrated linker** — 多 TU 與 `.o`/`.wasm` 物件合併、符號解析、`.a` 惰性
  載入、重定位、DCE、`crt0` 合成與連結映射表。
  Multi-TU and object merging, symbol resolution, lazy archive members, relocations, DCE,
  `crt0` synthesis, and link maps.
- **libc 執行期 runtime** — 最小化獨立式 C 函式庫，由 wvmcc 自行編譯為 `libc.a` 並安裝於
  sysroot（stdio、stdlib、string、ctype、math with errno 契約等）。
  A minimal freestanding libc built by wvmcc itself into a sysroot (stdio, stdlib, string,
  ctype, math with the errno contract, …).
- **一致性 Conformance** — 以 ISO/IEC 9899:2017 為準的目錄與測試套件
  （`docs/standard/` + `tests/standard/`）：526 條測試，`status-supported` 520/520 全綠；
  兩條 deferred 失敗為預期的一致性訊號（`_Thread_local` 與 VLA 約束診斷）。
  A C17 catalog + suite: 526 tests, status-supported 520/520 green; the two deferred failures
  are the intended conformance signal.
- **工具 Tooling** — `--version`、`-E`、`--ast`、`--map`、sysroot 解析、CPack 打包
  （`.deb`/`.pkg`/`.tar.gz`）與 GitHub Actions 發佈管線。
  `--version`, `-E`, `--ast`, `--map`, sysroot resolution, CPack packaging, and the GitHub
  Actions release pipeline.
