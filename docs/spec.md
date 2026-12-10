# WVMCC Spec (Hosted and Freestanding, WasmModule IR)

## Goals
- C17 compiler with two kinds of implementation (4p6): the default (Linkable) mode is a hosted implementation that links the bundled libc (`__STDC_HOSTED__` is `1`); `-ffreestanding` is a freestanding implementation that links no libc (`__STDC_HOSTED__` is `0`). No WASI. No reliance on host syscalls; only pure computation and explicit imports chosen by us.
- Output format: WasmVM `WasmModule` as the final IR/module. Codegen lowers the typed AST directly to `WasmModule`; there is no separate IR layer.
- Initial focus: correctness and clean architecture over optimizations.

## Language Scope (M0 → M2)
- M0: Core C17 expressions/statements, scalar types, pointers, arrays, functions, structs/unions/enums, qualifiers, usual arithmetic conversions, control flow, function prototypes.
- M1: Declarations + initializers (scalars/aggregates), compound literals, designators, flexible array members, bitfields (documented layout).
- M2: Variadics (ABI-limited), `_Static_assert`, `_Alignof`, `_Noreturn`, `_Generic` later.
- Deferred initially: `_Complex`, atomics (`_Atomic`, `<stdatomic.h>`), `<threads.h>`.
  - VLAs (#173): `__STDC_NO_VLA__` is not defined (6.10.8.3): VLAs and variably modified types are supported (#293–#299). A block-scope VLA object is supported (#293, #294, #295): any of its bounds may be variable (`int a[n]`, `int a[n][m]`, `int a[3][m]`, `struct S a[n]`), including in the first clause of a `for`. Its bounds are evaluated each time the declaration is reached, outermost first, and a bound that is not greater than zero traps. It lives on the shadow stack and is released when execution leaves its scope (see `docs/codegen.md`). The shadow stack grows on demand; `--max-memory=1:<pages>` sets its maximum (`docs/codegen.md`), and a VLA that does not fit traps at its declaration. `sizeof` of any VLA operand evaluates the operand and gives its run-time size (6.5.3.4p2); at block scope so do `sizeof` and `_Alignof` of a VLA type name (`int[n][m]`), and `_Alignas` takes one. Indexing and pointer arithmetic use the run-time element size (`a[i][j]`, `&a + 1`). A VLA too large to allocate (more than 2^60 bytes, or past mem[1]'s maximum) traps at its declaration. A VLA live at a `setjmp` call survives a `longjmp` back to it (#298). At block scope a pointer to a VLA is supported too (#295): an object (`int (*p)[n]`, `int (*ps[2])[n]`, a `static` one), and a type name in a cast, a compound literal (`(int (*)[n]){…}`), `sizeof` and `_Alignof`; and so is a typedef of either (`typedef int T[n]; T x;`). Its bounds are evaluated each time the declaration or type name is reached, a typedef's also when no object is declared with it, and a use of the typedef-name does not evaluate them again; a bound that is not greater than zero traps, and so does a type of more than 2^60 bytes; `sizeof` of a variably modified type that is not a VLA type (`sizeof(int (*)[n])`) is a constant and does not evaluate its bounds. Whether pointers to VLAs of different sizes are assigned to each other is not checked, at compile time or at run time. No `goto` or `switch` may jump into the scope of an identifier of variably modified type. Every other variably modified type is still rejected with a diagnostic — a VM type at file scope, in a struct or union member, or in a `_Generic` association (6.5.1.1p2); a VLA compound literal (6.5.2.5p1); an object of variably modified type with `extern` (6.7.6.2p2); a VLA with `static`, `_Thread_local` or `extern`, or with an initializer, is rejected as C17 requires (6.7.6.2p2, 6.7.9p3). A parameter's outermost array bound (`int a[n]`, `int a[*]`) is adjusted to a pointer. In a prototype that is not a definition a parameter may be variably modified (`int a[n][m]`, `int a[*][*]`, `int (*)[*]`), also in a block-scope prototype, a function pointer and a type name; its bounds are treated as `[*]` and never evaluated (6.7.6.2p5). So may a definition's parameter (`int a[n][m]`, `int (*p)[n]`): on entry its bounds are evaluated, in parameter order and outer first, the outermost one too (6.9.1p10); the outermost bound, which adjustment to a pointer removes, may be 0, and any other bound not greater than zero traps. A parameter whose adjusted type is not variably modified (`int a[n]`) has no bound evaluated. `[*]` anywhere else than in a prototype that is not a definition is rejected (6.7.6.2p4, 6.7.6.3p12), and so is `[static *]`.

## Freestanding Constraints
- No standard library. Programs may not call `printf`, `malloc`, etc.
- Entry point: configurable (e.g., `_start` or `main`) but no runtime provided by us in M0.
- Environment: linear memory only; any I/O must be via explicit imports the user defines.

## Data Layout & ABI (wasm64)
- Endianness: little-endian.
- Pointer size: 64-bit; `size_t`/`ptrdiff_t` are 64-bit. `long` is 64-bit (LP64 model on Wasm64). `int` remains 32-bit.
- Alignment: natural (1/2/4/8). Struct layout follows wasm64/Clang-like natural alignment; document padding.
- `char` signedness: implementation-defined; default to signed (`-funsigned-char` available later).
- `long double`: initially aliased to `double`.
- Variadics: supported with wasm64-compatible ABI; validate alignment rules via tests.

## Architecture
- Frontend:
  - Preprocessor / Tokenizer: use the streaming `Tokenizer` and `Preprocessor` which emit `PPToken`s.
  - Parser: hand-written recursive descent with declarator grammar; recovery at `;`/`}`/`,`.
  - AST: typed nodes, source spans; casts inserted during semantic analysis.
  - Semantics: scope stacks (file/block/function/tag), type system (qualifiers, arrays, functions, pointers), conversions, constant folding, diagnostics.
- Backend (codegen):
  - No separate IR: `src/codegen/` walks the typed AST and emits a `WasmModule` directly (see `docs/codegen.md` and `docs/lowering-plan.md`). Constant folding happens in semantic analysis.
  - Maps C types onto the WasmVM op set (`i32/i64/f32/f64`); aggregates live in linear memory.
  - Calling convention: wasm64-compatible; spill to linear memory as needed.
  - Final output is `WasmModule`; lowering to the wasm binary is handled by `WasmVM::module_encode`.
- Linker:
  - `src/link/` merges translation units and `.o`/`.wasm` objects, resolves symbols, pulls archive members lazily, applies relocations, eliminates dead code, and synthesizes `crt0` (freestanding builds skip linking via `-ffreestanding`).

## Translation Phases (C17 §5.1.1.2)
- Phase 1: Source mapping + trigraphs
  - Assume UTF-8 input; replace trigraphs (`??=`→`#`, etc.); normalize EOL to `\n`; ensure final newline.
- Phase 2: Line splicing
  - Delete backslash-newline pairs; only the last backslash on a physical line is eligible.
- Phase 3: Preprocessing tokenization + comments
  - Decompose into pp-tokens and whitespace; replace comments with a single space; retain newlines; error on partial pp-token/comment at EOF.
  - Implemented via streaming `Tokenizer` (lookahead supported) and `SourceBuffer`.
- Phase 4: Directives + macro expansion
  - Implement `#define/#undef/#include/#if/#ifdef/#ifndef/#elif/#else/#endif`, `_Pragma` later; expand object/function-like macros; delete directives; includes processed recursively (phases 1–4).
  - Single-pass executor consumes streamed tokens; detects directives at line starts and executes inline.
  - See `docs/preprocessor.md` for detailed directive architecture, data structures, phased plan, and testing strategy.
- Phase 5: Char constants and strings
  - Convert escapes to execution set (UTF-8 initially).
- Phase 6: Adjacent string literal concatenation
  - Concatenate with correct prefixes (`L`, `u8`, `u`, `U`).
- Phase 7: Token conversion + compilation
  - Convert pp-tokens to language tokens; parse/type-check; lower to IR → `WasmModule`.
- Phase 8: Linkage
  - Freestanding: produce a single `WasmModule`; external refs either imports or errors.

### Preprocessing Tokens (PPToken)

Per C17 §6.4, Phase 3 decomposes the character stream into preprocessing-tokens and sequences of whitespace. We will represent both pp-tokens and whitespace as tokens, with explicit new-line tokens to preserve directive boundaries and macro spacing.

- Kind enum:
  - `header-name` (only recognized in `#include` context)
  - `identifier`
  - `pp-number`
  - `character-constant`
  - `string-literal`
  - `punctuator`
  - `whitespace` (one or more of space, HT, VT, FF)
  - `newline` (`\n` after Phase 1 normalization)
  - `other` (each non-white-space character that cannot be one of the above)

- Punctuators supported (C17 + preprocessor):
  - Single-char: `[](){}.,;&*+-~!/%<>^|?:=#` and digraphs: `<: :> <% %> %:`
  - Multi-char: `-> ++ -- << >> <= >= == != && || ... *= /= %= += -= <<= >>= &= ^= |= ##`
  - Note: `##` and `#` are only meaningful within macro contexts but still tokenized as punctuators.

- Source tracking:
  - `SourcePos { fileId, line, column, offset }`
  - `SourceSpan { begin, end }` attached to every token.

- Whitespace representation:
  - We emit `whitespace` tokens for contiguous runs of space/tab/vtab/form-feed.
  - We emit `newline` tokens for each `\n`. Comments replaced by a single space become a `whitespace` token of length 1.
  - This explicit model simplifies `#`-at-line-start detection and macro expansion spacing rules without relying on per-token trivia.

- Proposed C++ representation (conceptual):
```
enum class PPTokenKind {
  HeaderName,
  Identifier,
  PPNumber,
  CharConst,
  StringLiteral,
  Punctuator,
  Whitespace,
  Newline,
  Other
};

enum class PPPunctuator {
  LBracket, RBracket, LParen, RParen, LBrace, RBrace,
  Dot, Arrow, Comma, Semicolon, Colon, Question,
  Plus, Minus, Star, Slash, Percent, Tilde, Bang,
  Amp, Pipe, Caret,
  Lt, Gt, Le, Ge, EqEq, Ne,
  Shl, Shr, AndAnd, OrOr,
  Ellipsis,
  Assign, MulAssign, DivAssign, ModAssign, AddAssign, SubAssign,
  ShlAssign, ShrAssign, AndAssign, XorAssign, OrAssign,
  Hash, HashHash,
  Digraph_LBracket, Digraph_RBracket, Digraph_LBrace, Digraph_RBrace,
  Digraph_Hash, Digraph_HashHash
};

struct SourcePos { int fileId; int line; int column; std::size_t offset; };
struct SourceSpan { SourcePos begin; SourcePos end; };

struct PPToken {
  PPTokenKind kind;
  SourceSpan span;
  std::string lexeme;      // raw bytes after phases 1–3
  std::optional<PPPunctuator> punct; // when kind == Punctuator
  struct HeaderInfo { enum Type { Angle, Quote } type; };
  std::optional<HeaderInfo> header;   // when kind == HeaderName
};

using PPTokenStream = std::vector<PPToken>;
```

- Notes:
  - `header-name` tokens carry `HeaderInfo::type` to distinguish `<...>` vs `"..."` forms and retain raw lexeme; only recognized when the first non-space token after `#include`.
  - `pp-number` retains raw bytes; semantic interpretation (e.g., UCNs in identifiers) is deferred until later phases.
  - Explicit `newline` tokens mark logical line boundaries; `whitespace` runs may be coalesced by later stages.
  - Extended characters are UTF-8; tokenization treats them as part of identifiers/literals where allowed.

## Developer Workflows
- Build: `cmake -G Ninja -S . -B build && cmake --build build` (Ninja is recommended; any CMake generator works).
- Run: `wvmcc source.c -o out.wasm` (CLI emits WasmModule → wasm or native WasmVM format depending on support).
  - Preprocess: `src/pp` performs phases 1–4 before lexing/parsing.
- Tests:
  - Unit: C++ tests for lexer/parser/semantics/codegen.
  - E2E: compile small freestanding programs (no I/O), e.g., arithmetic, branches, function calls; validate results by reading memory/return values via a test harness.
  - Diagnostics: en-US messages in M0; plan switch to zh-TW as primary in a later milestone.

## Project Conventions
- C++20 only; minimal dependencies.
- Tree:
  - `src/pp/` (tokenizer + preprocessor)
  - `src/parser/` (lexer, parser, AST, semantics)
  - `src/codegen/` (AST → `WasmModule` lowering, layout, symbol table, reloc)
  - `src/link/` (integrated linker)
  - `src/exec/` (CLI driver)
  - `runtime/` (minimal freestanding libc → `libc.a`)
  - `tests/{unit,standard}/`

## Milestones
- M0: Parse/type-check core C; IR gen for expressions/statements; lower to minimal `WasmModule`; run pure computation programs in WasmVM.
  - Preprocessor M0: implement phases 1–3 fully; phase 4 with `#include`, object-like `#define`, basic `#ifdef` family. See `docs/preprocessor.md` for specifics.
- M1: Initializers/aggregates/struct layout tests; function calls across files; basic diagnostics.
  - Preprocessor M1: full macro expansion (function-like, `#`, `##`), `_Pragma`, `#line`, precise whitespace rules. See `docs/preprocessor.md`.
- M2: Variadics, `_Alignof/_Static_assert`, bitfields; improved IR passes.

## Open Topics
- Exact mapping of struct/union layout to WasmVM memory: confirm rules against Clang wasm64 and freeze.
- Module format details: emit `.wasm` via `module_encode`; consider WasmVM-native serialization if needed.
- Dependency integration: WasmVM discovered via `cmake/FindWasmVM.cmake`; keep `#include <WasmVM.hpp>`.
- CLI flags: `-target wasm64`, `-funsigned-char`, `-fno-long-double`, output selection.
 - Include search paths and file I/O: add `-I` handling; define default search order.

## Implementation-Defined Behavior (Defaults in M0)
- Data model:
  - Pointer width: 64-bit; `sizeof(void*) == 8`; `size_t`/`ptrdiff_t` are 64-bit.
  - Integer widths: `char` 8-bit, `short` 16-bit, `int` 32-bit, `long` 64-bit, `long long` 64-bit. (LP64 model on Wasm64; `long` and pointers are 64-bit, `int` stays 32-bit.)
  - Endianness: little-endian.
- `char` signedness:
  - Default: signed. Flag: `-funsigned-char` to switch.
- Floating point:
  - `float`/`double`: IEEE-754 binary32/binary64 → `f32`/`f64`.
  - `long double`: alias to `double` in M0. Flag: `-flong-double=64` (enforced).
  - Contraction (C17 §6.5p8): wvmcc never contracts floating expressions; the
    `FP_CONTRACT` state is permanently **OFF** (see Standard pragmas below).
- Standard pragmas (C17 §6.10.6p2): `#pragma STDC FP_CONTRACT`,
  `#pragma STDC FENV_ACCESS` and `#pragma STDC CX_LIMITED_RANGE`, each with
  `ON`, `OFF` or `DEFAULT`, are accepted in the directive and the `_Pragma`
  form with no diagnostic and no effect:
  - `FP_CONTRACT` (§7.12.2): `ON` merely permits contraction, and wvmcc never
    contracts, so every setting is honored vacuously.
  - `FENV_ACCESS` (§7.6.1): the default state is **off** (§7.6.1p2,
    implementation-defined). wvmcc provides no `<fenv.h>` and WasmVM has no
    floating-point status flags or control modes, so no program can observe
    the state.
  - `CX_LIMITED_RANGE` (§7.3.4): wvmcc defines `__STDC_NO_COMPLEX__` and has no
    complex types, so there is nothing for the state to govern.
  - Placement (§7.3.4p2, §7.6.1p2, §7.12.2p2: outside external declarations or
    before every explicit declaration and statement of a compound statement)
    is not checked; a pragma elsewhere is accepted the same way.
  - A `STDC` pragma not of one of these forms (an unknown name, a missing or
    unknown switch, extra tokens) is undefined behavior (§6.10.6p2, J.2); wvmcc
    gives it the unknown-pragma warning (`#pragma: <text>`) and ignores it.
- Floating-point accuracy (C17 §5.2.4.2.2p6, §7.12p1) and math error handling (§7.12.1):
  - Basic operations (`+ - * /`, comparisons, conversions): correctly rounded
    to nearest-even, inherited from WebAssembly's IEEE-754 `f32`/`f64`
    semantics. No contraction, no excess precision (`FLT_EVAL_METHOD == 0`).
  - `<math.h>` library accuracy is implementation-defined: portable software
    implementations (no hardware intrinsics). Exactly-representable cases
    (integer `pow` exponents, `frexp`/`ldexp`/`scalbn`/`modf`, `fmod`,
    perfect squares) are exact; transcendentals are range-reduce + polynomial
    with observed error well under `1e-9` at the conformance-tested points.
    No formal ULP bound is claimed. `<complex.h>` is deferred
    (`__STDC_NO_COMPLEX__`).
  - Error handling: `math_errhandling == MATH_ERRNO` (floating exceptions are
    not raised — no fenv). A **domain error** sets `errno = EDOM` and returns
    NaN. A **pole error** or **overflow** sets `errno = ERANGE` and returns
    `±HUGE_VAL` (= `±INFINITY`). **Underflow** returns the correctly signed
    zero and leaves `errno` untouched (§7.12.1p6 implementation choice).
    A quiet-NaN argument propagates without touching `errno`; no libm call
    ever clears `errno` (§7.5p3).
- Alignment & layout:
  - Fundamental alignments: `char` 1, `short` 2, `int`/`float` 4, `long`/`double`/`long long` 8.
  - Struct/union: natural alignment with padding; follows Clang wasm64 rules.
  - Bitfields: allocation order defined left-to-right within storage unit; LSB index 0 for unsigned.
  - Bit-field types (C17 §6.7.2.1p5, implementation-defined; #326): a bit-field
    declared `long`, `unsigned long`, `long long` or `unsigned long long` keeps
    that type in an expression, whatever its width; it is not promoted to
    `int`. With `struct S { unsigned long f : 3; } s;` and `s.f = 1`,
    `sizeof(s.f + 0)` is 8 and `s.f > -1` is 0. Clang and GCC differ: such a
    field narrower than 32 bits becomes `int`, so the same two expressions give
    4 and 1 (measured by Claude on 2026-11-19 with Apple clang 17.0.0 and
    Homebrew GCC 15.2.0 on macOS arm64; widths 3, 31, 32 and 40, all four
    types).
  - `max_align_t`: 8.
- Characters and execution set:
  - Source/execution charset: UTF-8 in M0.
  - Basic source/execution character sets conform to C17 §5.2.1 (letters A–Z/a–z, digits 0–9, 29 graphics, space, HT/VT/FF, and in execution: alert, BS, CR, NL). Each member fits in one byte.
  - Decimal digit values are consecutive; end-of-line is treated as a single new-line in source.
  - Null character (all-zero byte) exists in execution set and terminates strings.
  - Extended characters: allowed via UTF-8 and universal character names (UCNs) in identifiers/literals; mapping to execution set is UTF-8 in M0.
  - Escape processing applied per phases 5–6; UCNs supported in literals/identifiers as per later milestone.
  - Literal encodings (C17 §6.4.4.4p11, §6.4.5p6; implementation-defined):
    - Unprefixed and `u8` string literals and character constants: UTF-8. An octal or hexadecimal escape specifies one byte; a source character or UCN becomes its UTF-8 sequence.
    - `u` (`char16_t`): UTF-16; a code point above U+FFFF in a string literal becomes a surrogate pair.
    - `U` (`char32_t`) and `L` (`wchar_t`, a 32-bit `int`): UTF-32.
    - An octal or hexadecimal escape in a prefixed literal specifies one code unit of the literal's type.
    - A `u`, `U` or `L` character constant must denote exactly one code unit: one that contains more than one character (`L'ab'`), or a character needing more than one code unit (`u'\U0001F600'`), is rejected with a diagnostic.
    - An unprefixed character constant of more than one byte — several characters (`'ab'`), or one character whose UTF-8 form is several bytes (`'é'`) — has the value of its bytes packed as unsigned, first byte most significant, keeping the last four, read as `int` (C17 §6.4.4.4p10): `'ab'` is 0x6162, `'abcde'` is 0x62636465, `'a\xff'` is 0x61FF, `'é'` is 0xC3A9. No diagnostic is given.
    - In `#if` and `#elif` an unprefixed character constant, single or multi-byte, has the same value as in an expression (§6.10.1p4): `'\n'` is 10, `'\xff'` is -1.

### Trigraph Sequences (C17 §5.2.1.1)
Replacement is done in Phase 1, before any other processing:

| Trigraph | Replaces |
| - | - |
| `??=` | `#` |
| `??(` | `[` |
| `??/` | `\\` |
| `??)` | `]` |
| `??'` | `^` |
| `??<` | `{` |
| `??!` | `|` |
| `??>` | `}` |
| `??-` | `~` |

Any `?` not starting one of the above trigraphs is left unchanged.

- `_Bool`:
  - Size: 1 byte; `true` = 1, `false` = 0; non-zero converts to 1.
- Pointers:
  - Null representation: all-zero.
  - Function vs object pointers: distinct; no casting between them in M0.
  - `void*`: aligned to hold any object pointer.
- Variadics (ABI):
  - Default promotions: per C17 (float→double; small integers→int).
  - Calling convention: wasm64; extra args spilled per ABI definition (documented later). `va_list` representation deferred until M1/M2.
- Enums:
  - Underlying type: `int` unless values exceed range.
- `setjmp/longjmp`:
  - Unsupported in M0; implemented in M2 (#133) once WasmVM v1.5 made exception
    handling usable.
  - Carried by one Wasm exception tag, `env.__wvmcc_longjmp`, with payload
    (jmp_buf address, value). `longjmp` throws it; a function that calls
    `setjmp` catches it around its whole body and, if the buffer names that
    frame, resumes at the setjmp site with the stack pointer as it was at that
    setjmp call, so VLAs live there survive (#298). A buffer
    naming another frame is rethrown, so a jump passes through intervening
    frames that use setjmp themselves.
  - `jmp_buf` is `long[2]`: the frame pointer that armed it, and which setjmp
    call it was.
  - The tag is defined and exported by libc's `setjmp.c`, so setjmp needs the
    hosted runtime and is rejected under `-ffreestanding`.
  - `setjmp` is a macro over `__builtin_setjmp`. Its placement is limited to the
    contexts 7.13.1.1p4 permits; anything else, undefined under p5, is a
    compile-time error.
  - A `longjmp` with no matching `setjmp` is undefined behaviour in C; the throw
    escapes the module and the host decides the outcome.
- Undefined behavior policy:
  - Signed overflow, division by zero, invalid shifts: undefined; no traps by default.
  - Optional diagnostics via future flag (e.g., `-fdiagnose-ub`).
- Preprocessor specifics:
  - Whitespace: comments replaced by a single space; newlines retained; other whitespace collapsed or retained as needed for token boundaries.
  - Includes: current working directory only in M0; `-I` added in M1.
  - Macros: object-like in M0; function-like, `#` stringize, `##` paste, `_Pragma`, `#line` in M1.
