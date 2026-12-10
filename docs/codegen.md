# C17 to WasmVM Lowering Pipeline Documentation

This document provides comprehensive documentation for the C17 to WasmVM lowering pipeline implementation, detailing each component and their integration.

## Overview

The wvmcc compiler now includes a complete C17 to WasmVM lowering pipeline that transforms C17 source code into valid WebAssembly modules. This implementation follows the phased approach outlined in the lowering plan, with each phase building upon the previous ones to provide full C17 language support.

## Code Generation Components

### 1. TypeMap
The `TypeMap` component is responsible for converting C types to their WebAssembly equivalents and providing type information for memory operations.

**Key Features:**
- Converts C types to Wasm `ValueType` (e.g., `int` → `i32`, `long`/pointers → `i64`)
- Calculates byte size and alignment for all C types
- Determines if a type is memory resident (structs, unions, arrays)
- Generates appropriate load/store instructions with memory indices

**Implementation Details:**
```cpp
WasmVM::ValueType toWasmType(const wvmcc::parser::TypeNodePtr& type) const;
size_t byteSize(const wvmcc::parser::TypeNodePtr& type) const;
size_t byteAlignment(const wvmcc::parser::TypeNodePtr& type) const;
bool isMemoryResident(const wvmcc::parser::TypeNodePtr& type) const;
WasmVM::WasmInstr makeLoad(const wvmcc::parser::TypeNodePtr& type, uint8_t memidx) const;
WasmVM::WasmInstr makeStore(const wvmcc::parser::TypeNodePtr& type, uint8_t memidx) const;
```

### 2. SymbolTable
The `SymbolTable` manages symbol information with proper scoping and variable tracking.

**Key Features:**
- Scope-stacked symbol management
- Tracks different symbol types (ScalarLocal, MemoryLocal, GlobalScalar, GlobalMem, FuncSymbol)
- Supports nested scopes with proper lookup and definition
- Handles symbol visibility and lifetime

**Implementation Details:**
```cpp
void pushScope();
void popScope();
bool define(const std::string& name, const VarInfoStruct& info);
std::optional<VarInfoStruct> lookup(const std::string& name) const;
```

### 3. TypeIndexCache
The `TypeIndexCache` deduplicates function types to avoid redundant entries in the Wasm module.

**Key Features:**
- Interns `FuncType` objects to prevent duplication
- Maintains a mapping from function types to indices in the module's type section
- Provides efficient lookup for existing function types

**Implementation Details:**
```cpp
WasmVM::index_t intern(const WasmVM::FuncType& funcType);
std::optional<WasmVM::index_t> getIndex(const WasmVM::FuncType& funcType) const;
```

### 4. GlobalDataAllocator
The `GlobalDataAllocator` manages static data allocation and string literal handling.

**Key Features:**
- Allocates space for static data with proper alignment
- Interns string literals and tracks their addresses
- Generates Wasm data segments for static content

**Implementation Details:**
```cpp
size_t allocate(size_t size, size_t align);
size_t internString(const std::string& str);
std::vector<WasmVM::WasmData> getDataSegments() const;
```

### 5. FunctionCodegen
The `FunctionCodegen` component generates WebAssembly code for individual functions.

**Key Features:**
- Per-function code generation with instruction buffering
- Local variable allocation and tracking
- Control flow stack management for break/continue handling
- Expression and statement emission with proper Wasm instruction generation

**Implementation Details:**
```cpp
WasmVM::WasmFunc generate(const wvmcc::parser::FunctionDefPtr& funcDef, 
                          const wvmcc::parser::Semantic& semantic);
void emitExpr(const wvmcc::parser::ExprPtr& expr, bool needLValue = false);
void emitStmt(const wvmcc::parser::StmtPtr& stmt);
```

### 6. ModuleCodegen
The `ModuleCodegen` component orchestrates the entire module generation process.

**Key Features:**
- First pass: symbol registration and function import/definition
- Second pass: actual function body generation
- Memory setup with proper Wasm64 memory configuration
- Global variable and string literal handling

**Implementation Details:**
```cpp
WasmVM::WasmModule generate(const wvmcc::parser::TranslationUnitPtr& tu);
void setupMemory();
void setupGlobals();
void firstPass(const wvmcc::parser::TranslationUnitPtr& tu);
void secondPass(const wvmcc::parser::TranslationUnitPtr& tu);
```

## Memory Model

The implementation follows the Wasm64 memory model with a 4-bit namespace:

```
memidx  Purpose
─────   ─────────────────────────────────────────────────────
  0     Heap + Static data (Wasm64 i64 addresses)
        [0..7]          reserved (null pointer sentinel)
        [8..static_end) static data: aggregates, string literals (BSS/rodata)
        [static_end..)  future heap (malloc)
  1     Shadow stack (Wasm64 i64 addresses, grows upward from 0, #300)
        [0..SP)         argv block, then call frames (address-taken locals,
                        aggregate locals), variadic spills and VLAs
 2–14   Explicit per-object placement via
        __attribute__((wvmcc_memidx(N))) on a file-scope/static object
        (both freestanding and linkable/multi-TU; see below).
   15   Reserved — the function-pointer tag (`kFuncPtrTag`); never a data memory,
        so NULL (0) is never a valid function pointer.
```

#### Explicit placement: `__attribute__((wvmcc_memidx(N)))`

A file-scope or `static` object can be placed in linear memory `N` (2..14)
instead of the default mem[0]:

```c
__attribute__((wvmcc_memidx(2))) int counter = 5;   // lives in mem[2]
```

`ModuleCodegen::registerGlobalVar` reads the attribute, stamps `GlobalMem.memidx`,
bumps `maxDataMemidx_` (`ensureMemory`), and emits the initializer data segment
into `(memory N)`. A named access compiles to a direct `(memory N)` load/store;
`&counter` decays to a pointer tagged with nibble `N`, so an opaque deref
dispatches to mem[N] via the tagged path below.

How memory `N` comes to exist depends on the compile mode:

- **Freestanding** (`-ffreestanding`): `ensureMemory` defines mem[N] locally,
  filling any gap so memory indices stay contiguous.
- **Linkable** (the default, multi-TU): the TU *imports* `env.__memory_N`
  (`materializeMemoryImports`, run after firstPass), so the object declares the
  memory it references. The linker's crt0 (`Crt0Synth`) drops every `env`
  memory import (`__linear_memory`, `__stack_memory`, `__memory_N`) and
  recreates that many local memories at the same indices. Per-TU static data —
  across *all* memories — is rebased by the merger's single per-TU delta
  (`ModuleMerge`); because each TU allocates offsets from one counter, the
  uniform shift keeps objects disjoint within every memory simultaneously, so no
  per-memory merge logic is needed. `__heap_base` is computed from mem[0]
  segments only.

  A cross-TU `extern` reference to a placed global works when the `extern`
  declaration carries the same `wvmcc_memidx(N)` attribute (the shared-header
  idiom) — `readPlacementMemidx` honors it on both the defining and referencing
  paths, so the imported address-global is dereferenced against the right
  memory. An *unannotated* `extern` of a placed global still resolves its
  address but reads mem[0] (the default) — a silent mismatch, the same hazard as
  declaring `extern` with the wrong type; keep the attribute in a shared
  header.

### Tagged pointers (cross-memory dereference)

A C pointer value must work no matter which memory its target lives in, yet the
deref site (`*p`, `p->m`, `p[i]`) cannot statically know whether a given pointer
points at the heap (mem[0]) or the shadow stack (mem[1]). To bridge the two
memories without merging them, a pointer **value** carries its target `memidx`
in the high nibble of the i64 (bit 60, `kMemidxShift`); the low 60 bits hold the
byte offset (`kPtrOffMask`).

- Taking an address (`&local`, array/aggregate decay) ORs in the object's tag
  (`emitApplyTag`); mem[0] needs no tag (nibble 0), so only shadow-stack (mem[1])
  and explicitly-placed (mem[N], N≥2) addresses set a nibble.
- A *named* lvalue resolves to a statically known memory (`addressKind` carries
  the concrete `memidx`) and uses a direct `load`/`store` with that memidx.
- An *opaque* pointer-rooted lvalue (`addressKind` → `Dynamic`: deref, `->`,
  pointer indexing, call results, casts, pointer arithmetic) is dispatched at
  runtime (`emitDynLoad`/`emitDynStore`): branch on the nibble (an N-way chain
  sized by the highest live memidx), mask it off, then `load`/`store` from the
  selected memory. A nibble above that bound names a memory this TU never
  imported, so the access traps (`unreachable`, #153) rather than falling
  through to mem[0]. A TU that dereferences pointers into mem[N] must therefore
  declare a `wvmcc_memidx(N)` object (the shared-header idiom above) even if it
  only receives such pointers. libc TUs declare none — their bound is 1 — so a
  mem[N≥2] pointer passed to a libc routine traps.

**The tag comes from the root pointer (#341).** Objects are smaller than 2^60,
so pointer arithmetic never changes the tag. A Dynamic access is therefore kept
as the pointer value it is rooted at plus a byte offset (`DynAddr`): `p->m` is
(`p`, offset of m), `p[i]` and `*(p ± i)` are (`p`, ±i·size), `.m` / `[i]` of one
of those adds to its offset, and anything else (a call result, a cast, `?:`, a
struct parameter) is its own root at offset 0. The access reads the nibble from
the root alone and addresses `(root & kPtrOffMask) + offset`:

```wasm
local.get $p  i64.const 60  i64.shr_u  i32.wrap_i64  local.set $tag
local.get $p  i64.const 0x0FFFFFFFFFFFFFFF  i64.and  (+ offset)  local.set $addr
local.get $tag  i32.const 1  i32.eq
if   local.get $addr  i64.load 1
else local.get $tag  i32.const <bound>  i32.gt_u  if unreachable end
     local.get $addr  i64.load 0
end
```

A pointer held in a Wasm local is read at the access rather than copied, so
every access through `p` computes the same tag and masked root from the same
value. Codegen caches nothing; the optimizer's generic passes do the reuse —
common subexpressions (O2/Os) merge the tag and mask of `p->x` and `p->y`, and
loop-invariant code motion (O2) moves them out of a loop over `p[i]`. The bound
trap sits in the last `else`, after the tag computation, so that computation is
free of traps and may move while the trap still happens only on an access.
Assignment, compound assignment, `++`/`--`, bit-field writes and aggregate
copies take the same (root, offset); `++`/`--` and compound assignment cache it
once (`materializeLValueOnce`).

This is what makes the `&local`-passed-to-a-helper idiom work (issue #78) — it is
pervasive in real C and in the M2 runtime libc (`vfprintf` builds a local output
context and calls `do_format(&o, …)`, etc.), so the conformance run-suite under
`tests/standard/` exercises it implicitly. (Caveat: a pointer laundered through an
integer *typedef* such as `<stdint.h>`'s `uintptr_t` can still mis-size to i32 and
truncate the tag — that is the separate typedef-resolution gap, not a flaw in this
scheme.)

#### Claiming a type's memory: `__attribute__((wvmcc_memspace(N)))` (#333)

The dispatch above costs a chain of `if`s on every access through a pointer.
When every object of a struct or union type is known to live in one memory, the
type can say so, and accesses through pointers to it skip the dispatch:

```c
struct __attribute__((wvmcc_memspace(4))) node { long key; struct node *next; };

long key_of(struct node *n) { return n->key; }
/* local.get n; i64.const <tag mask>; i64.and; i64.load 4 */
```

- The attribute goes right after `struct` / `union` and only on a definition
  (a bodyless reference carrying it is an error); other attribute names in that
  position are accepted and ignored. N is 0..14; mem[0] holds static data, so
  `wvmcc_memspace(0)` suits a type whose objects are all file-scope or static
  (or sit in mem[0] space grown with `__builtin_wvmcc_memory_grow(0, …)`), and
  mem[1] is the shadow stack, so `wvmcc_memspace(1)` suits a type that only ever
  lives in automatic objects. A type with no attribute has no claim, which is
  not the same as a claim for 0 (#337).
- A claimed access is one whose root pointer — the operand of `->`, of `*`, or
  the pointer being indexed — points to a claimed type: `p->m`, `(*p).m`,
  `p->a.b`, `p->arr[i]`, `p[i].m`, stores, compound assignment, `++`/`--`, and a
  whole-struct copy. `addressKind` answers `Claimed(N)`; the access masks the tag
  off and loads or stores memory N. A pointer to an unclaimed scalar type, even
  one taken with `&p->m`, still dispatches.
- Pointer values are unchanged: they still carry their tag, so a pointer to a
  claimed type can be handed to code that knows nothing of the claim.
- A claim for N ≥ 2 declares memory N for its TU, as
  `__builtin_wvmcc_memory_grow(N, …)` does (freestanding: defines it; linkable:
  imports `env.__memory_N`), so no `wvmcc_memidx(N)` anchor object is needed.
  Memories 0 and 1 always exist, so a claim for 0 or 1 declares nothing.
- An unclaimed struct or union that embeds a claimed one (or an array of it)
  takes that claim for the checks below; embedding members claimed for two
  different memories is an error, and so is a claimed type embedding a member
  claimed for another memory.
- Compile-time errors keep objects where the claim says they are: an object of a
  type claimed for N may be defined only where it lives in memory N — a
  file-scope object without `wvmcc_memidx`, a static local or a file-scope
  compound literal for N = 0; an automatic object for N = 1; a file-scope object
  placed with `wvmcc_memidx(N)` for N ≥ 2. Every other placement is rejected:
  for N = 0 that is automatic objects, compound literals inside a function and
  file-scope objects with `wvmcc_memidx(N ≥ 2)`; for N ≥ 1, static and
  file-scope objects (memory 0) and compound literals. Passing or returning
  a claimed type by value is rejected for every N, 0 included. An `extern`
  declaration defines nothing and is not checked.
- What the compiler cannot see is a pointer cast from an integer or from another
  pointer type that does not really point into memory N. By default such an
  access silently reads or writes memory N. `--check-memory-claims` adds one
  check per claimed access that traps (`unreachable`) when the tag is not N
  (for N = 0, any tag but 0); it is off by default and emits nothing then.
- A scalar type is claimed through a typedef (#336):

  ```c
  typedef uint64_t __attribute__((wvmcc_memspace(4))) tjs_heap_word;
  void zero(tjs_heap_word *p, int n) { for (int i = 0; i < n; i++) p[i] = 0; }
  /* every store: i64.and <tag mask>; i64.store 4 */
  ```

  The attribute may be written before the declaration specifiers, after them
  (at file or block scope), or after the declarator, and only on a typedef that
  declares a single name for a scalar type (not `void`); anywhere else — an
  object, a function, a pointer, array, function, struct or union typedef — it
  is an error. The parser resolves scalar typedef-names to their builtin
  specifiers (`typedef_simple`), so the claim travels with them
  (`TypeSpecifier::typedefMemspace`, then `TypeNode::memspace` on the Builtin
  node) and survives qualifiers and further typedefs (`typedef const
  tjs_heap_word W;` is claimed too); a typedef that claims a different memory
  for an already claimed type is an error. A claimed access is a dereference,
  an index or a store through a pointer to the claimed type, including compound
  assignment, `++`, a cast to that pointer type and pointer arithmetic on
  it. `tjs_heap_word *` and `uint64_t *` convert to each other silently, the
  value keeping its tag; the claim is not part of type identity. Everything
  else follows the struct rules above: the claim declares memory N,
  `--check-memory-claims` checks each access, an object of the type is placed
  only where it lives in memory N (so `tjs_heap_word v = *p;` as a local is
  rejected for N ≠ 1; use `uint64_t`), passing or returning it by value is
  rejected, and a struct that embeds it takes its claim.
- A claim is part of the type and is not recorded in object files: two TUs that
  see the same struct with different claims each compile against their own view,
  undiagnosed — the same hazard as an `extern` missing its `wvmcc_memidx`. Keep
  the definition in a shared header.

### Variable length arrays on the shadow stack

A block-scope VLA (#294) is not part of its function's frame. At its
declaration the function saves `__stack_pointer` in a local and evaluates the
bounds, outermost first (trapping unless each is greater than zero). The
array's (untagged) mem[1] address is `__stack_pointer`, aligned up to the
element's alignment when that is above 8, kept in a local; `__stack_pointer`
then moves past it by the byte size rounded up to 8, after the shadow-stack
reserve check below (#300). All of this goes through `emitVlaAlloc`.

Run-time sizes (#295). Each variable bound is evaluated once, where its
declaration or type name is reached (6.8p3), into an i64 local holding that
layer's element count. `FunctionCodegen::vlaCounts_` maps the bound's AST node
to the local, so every type that shares the node — the declared type, the type
of `a[i]`, of `&a`, of `*p` — finds the same count. `emitTypeSize` gives the
size of any type: an `i64.const` unless the type is a VLA type, whose size is
its counts multiplied by the constant size of its innermost non-array element.
Indexing, `ptr ± int`, `ptr - ptr` and `sizeof` use it. A missed site is an
internal error, not a silent `[1]`: `TypeMap::byteSize` reports a VLA type it
is asked to size. A type that allocates nothing — a pointer to a VLA, a typedef,
a cast's or a compound literal's type name — has its bounds evaluated and its
size checked the same way where it is reached (a typedef with no storage); its counts are locals of the same
activation, so they survive a longjmp back into it like any local.

Variably modified parameters (#296). A parameter whose adjusted type is
variably modified (`int a[n][m]`, `int (*p)[n]`) has its bounds evaluated on
entry (6.9.1p10): after the address-taken parameters are copied into the frame,
and before the body and its goto/setjmp dispatch, so once per call. Parameters
are taken in order, each outer first. The outermost bound, which adjustment to
a pointer removed, is evaluated for its side effects only and may be 0; the
others go through `emitVlaBounds` and the type through `emitVlaSizeChecks`, as
for a pointer to a VLA. A parameter allocates nothing, so it needs no frame and
no SP save. A parameter whose adjusted type is not variably modified
(`int a[n]`) has no bound evaluated.

The VLA pre-pass (`analyzeVlaScopes`) keeps two stacks (#295). The release
stack holds the declarations that allocate (`allocatesVla`), and feeds the
goto release and the setjmp SP save (#298). The VM stack holds every
identifier of variably modified type, and feeds the jump check (#297). Both
are decided on the declaration's resolved type, so `int a[3][n]` allocates and
`int (*p)[n]` is only on the VM stack.

Leaving the array's scope restores the saved value: falling off the end of its
block, of a `for` whose first clause declares it, or of a `switch` body; a
`break`, `continue` or `goto` that leaves the scope, including a `goto` back to a
point before the declaration (6.2.4p7, footnote 35). A loop or a backward
`goto` therefore reuses the same storage. A function that declares a VLA always
has a frame, so a `return` releases its VLAs through the epilogue.

### Shadow stack growth (#300)

The shadow stack grows upward: `__stack_pointer` starts at 0 and mem[1] starts
at one page. A function's frame is `[fp, fp + frameSize)` with `fp` the SP at
entry (aligned up for a frame holding an `_Alignas` object); the epilogue sets
SP back to `fp` (or to the caller's saved SP for a realigned frame), and a
longjmp resume sets it to the frame's end, `fp + frameSize`.

Every place that raises SP — a frame prologue, a variadic call's argument
spill, a VLA, and the start wrapper's argv block — first makes mem[1] reach the
new SP. The compare is inline; only when the new SP is past the end of mem[1]
does it call `__wvmcc_stack_grow(new_sp)`, which grows mem[1] by exactly the
pages needed and traps (`unreachable`) when it cannot, at the memory's maximum
(`--max-memory=1:<pages>`, below) or the engine's limit, or when the new SP
would be past 2^60 (#298):

```
local.get $end ; memory.size 1 ; i64.const 16 ; i64.shl ; i64.gt_u
if ; local.get $end ; call $__wvmcc_stack_grow ; end
local.get $end ; global.set $__stack_pointer
```

A freestanding module defines `__wvmcc_stack_grow` itself. A linkable TU that
defines a function imports `env.__wvmcc_stack_grow`; the linker defines it before
import resolution (`crt0::synthesizeStackGrow`), so every TU's import resolves to
the one definition, and the start wrapper calls it too.

The stack's limit is 2^60 bytes (#298), the first offset a tagged pointer
cannot name (memidx in bits 60–63). The grow helper refuses an end past it, so
SP stays below 2^60. A VLA traps (`unreachable`) at its declaration when its
size would be above 2^60 bytes. Each multiply of the size is checked before it
is done, from the innermost layer out (#295): with `bytes` the size so far, a
layer traps when its count is above `2^60 / bytes`. For `int a[n]` that is one
compare with a constant; above a run-time layer it divides by the run-time size.
The same checks run wherever a variably modified type's bounds are evaluated,
for a pointer to a VLA too.
So no VLA adds more than 2^60 bytes, and neither the byte count, its rounding to
8, nor `base + bytes` can wrap. Frames, variadic spills and argv add far less.

A longjmp resume first sets SP to the frame's end. In a function that also
declares a VLA, each setjmp site keeps SP as it was at its call in a local of
its own, written on the original call only, and the resume puts it back before
the site yields its value (#298). VLAs live at the call are above the frame's
end, so they survive; 7.13.2.1p2 makes it undefined to jump back after leaving
their scope, so the saved value is still right whenever the buffer is usable.

### The shadow stack and the optimizer (optimizations#13)

When optimizing (not `-O0`), wvmcc declares mem[1] to the wasm optimizer as a
shadow stack (`MemoryLevel::shadow_stack`, with `__stack_pointer`): within a
body, between calls, only wasm code touches it; bytes at or above SP are dead;
a frame object whose address never escapes is touched by its function alone;
and frame bytes are always inside mem[1] (the prologue grows it first, above).
The optimizer then turns such objects into locals and removes frame stores
nothing reads before the function returns (`shadow-frames`), and reuses loads
it can prove repeat (`load-store-elimination`). The library's design document
says what each promise allows.

The frames come from codegen: every frame slot `FunctionCodegen` lays out (an
address-taken local or aggregate, an sret buffer, an aggregate staging buffer,
a compound literal) is one object, (offset, size) from the frame pointer, which
only the prologue writes. `ObjectOptimizer.cpp` (`declareShadowStack`) checks
each frame -- an i64 frame-pointer local the function has, objects inside the
frame size -- and a failure is an internal error, like a stale relocation.

- `-c`: declared with the frames, before the object is written. The
  object then carries them, as the optimizer left them, in a `wvmcc.frames`
  section (object-format.md, #344).
- `-ffreestanding`: likewise, without the section.
- Linking: each TU linked from source is optimized on its own first, as
  `-c` would, with its frames. The linked module is then optimized again
  with mem[1] declared and every input's frames -- from its `wvmcc.frames`
  section, or in memory for a TU linked from source -- at the positions the
  merge gave their functions (#344). An object without the section adds no
  frames. Only that run inlines across functions, and at `-O2` it runs
  `load-store-elimination` and `shadow-frames` again after inlining, so a
  callee's stores into its caller's frame (an sret buffer, say) can go.
  When it inlines a callee that has a frame, the optimizer gives the caller
  a copy of that frame, so a function may then have several (#344, second
  part); an address-taken local of the callee becomes a local of the caller
  like the caller's own. Each inlined callee still restores `__stack_pointer`
  at its end, so after the last round of memory passes (the one that follows
  `constant-propagation`, optimizations#17) `stack-pointer-stores` removes
  a write of `__stack_pointer` that a later write overwrites with
  nothing between that could see it (no call, no read of it, nothing that may
  trap; frame-object accesses cannot trap) (#345, first step). On #345's
  sample, three callees inlined into `main`, the writes go 6 -> 4. Each
  inlined frame still has its own bump and growth check.

On all three paths the declaration also carries `address_bound` = 2^60
(#340): mem[1] never exceeds 2^60 bytes, since only `__wvmcc_stack_grow`
grows it (`__builtin_wvmcc_memory_grow` refuses memory 1) and it traps rather
than take the stack past 2^60 (#298). With the frames, the optimizer's
`constant-propagation` then knows a frame pointer is at most 2^60 minus the
end of its frame's objects, so the tag of an address inside the frame,
`(fp + k) | 1<<60`, is 1: the tagged dispatch on it folds to one `mem[1]`
access, and `block-simplify` drops the other arm and the bound check.

### Measuring and growing a memory

C reaches `memory.size` and `memory.grow` through two builtins. They are
recognized by name; no header declares them.

```c
long __builtin_wvmcc_memory_size(N);                       // current size, in pages
long __builtin_wvmcc_memory_grow(N, unsigned long delta);  // old size, or -1
```

- Sizes are in Wasm pages of 64 KiB. `__builtin_wvmcc_memory_grow` adds
  `delta` pages to memory `N` and returns the size before the call, or `-1`
  if the memory cannot grow that far; on `-1` the memory is unchanged. The new
  pages are zero-filled.
- `N` is the instruction's memory immediate, so it must be an integer constant
  expression in `0..14`. A non-constant `N`, or one outside that range, is a
  compile error (15 is the function-pointer tag, never a memory).
- mem[1] is the shadow stack, which only the compiler grows, as SP needs it
  (#300, above): `__builtin_wvmcc_memory_grow(1, …)` is a compile error, while
  `__builtin_wvmcc_memory_size(1)` is allowed.
- A call on `N >= 2` declares memory `N` for its translation unit, exactly as a
  `wvmcc_memidx(N)` object does: freestanding defines it, linkable imports
  `env.__memory_N`, and the TU's tagged-pointer dispatch covers it. No
  placed object is needed.
- A grown region is addressed like any other part of memory `N`: through a
  pointer whose high nibble is `N` (see the tagged-pointer model above).

Start-up sizes: mem[0] holds the static data, mem[1] is one page (it grows as
the stack needs, #300), and mem[2..14] one page each.

The libc `malloc` (`runtime/src/malloc.c`) owns the tail of mem[0]: it hands
out memory upward from `__heap_base` and grows mem[0] by the pages a request
needs. When mem[0] cannot grow that far (its `--max-memory` maximum, or a size
that cannot fit) it returns NULL with `errno` set to `ENOMEM`. It takes the
pages a grow adds to follow its own cursor, so nothing else in a program linked
with libc may grow mem[0].

#### Maximum size: `--max-memory=<memidx>:<pages>`

By default no memory declares a maximum, so `memory.grow` is bounded only by
the engine. `--max-memory=<memidx>:<pages>` declares memory `<memidx>`'s
maximum as `<pages>` 64 KiB pages; growing past it returns `-1`.

- `<memidx>` is `0..14`; `<pages>` is a decimal page count of at most 2^48
  (the 64-bit memory limit). The option repeats, once per memory.
- It applies where the memories are defined: with `-ffreestanding` the
  compiler declares the maximum on the module's own memory; in a linked
  program the linker's crt0 declares it on the memory it creates.
- It is an error to give it with `-c` (an object's memories are imports, and
  their limits are set at link time), to name a memory the final module does
  not have, to give a maximum smaller than the size the memory already needs at
  start-up, to give one memory two maxima, or to spell it any other way.

### The name section (#339)

Every module wvmcc writes carries the wasm `name` custom section, which
WasmVM v1.7 keeps as `WasmModule::names` (so wvmcc needs v1.7). `-s` and
`--strip-names` leave it out. `-g` is not used for it; it is kept for source
line information later. The names, decided by the maintainer on 2026-11-21:

- **Functions:** the C name. Two `static` functions of the same name in
  different translation units both keep it; names need not be unique.
- **Locals:** each parameter, and each C variable held in a wasm local, by its
  C name (an inner variable that shadows another gets the same name). A
  variable kept in the shadow-stack frame (address taken, or an aggregate) has
  no wasm local to name. The frame pointer is `$fp`; the compiler's other
  locals have no name.
- **What the compiler makes itself** is named as it already is at link time:
  an import by its import name; `__stack_pointer`, `__heap_base`; an
  address-global by its C symbol; memories `__linear_memory`,
  `__stack_memory`, `__memory_N`; the longjmp tag `__wvmcc_longjmp`; a data
  segment by its C object, a string literal `$str.<address>`; a static
  local's guard global `<function>.<variable>.guard`. The funcref table and
  its element segment have no name. Neither has the start wrapper, which has
  no link-time name to reuse (an implementation reading of this rule, not a
  separate decision).
- **No names** for labels, types, struct fields, type parameters or tag
  parameters: C has nothing that maps onto them here.
- **Module name:** the output file's name without its extension (`a.wasm`
  gives `a`); a `-c` object has none.

The linker carries each input's names to the defined item's place in the
output (`LinkContext::definedNames`) and builds the section once crt0 has run
(`phaseNames`); the optimizer moves it along with what each pass renumbers or
removes (optimizations!21), and pruning imports moves it down with the
defined items.

## Integration with Main Pipeline

The code generation is integrated into the main compilation pipeline in `src/exec/main.cpp`:

```cpp
// Replace empty module construction with:
wvmcc::codegen::ModuleCodegen codegen(sem);
auto module = codegen.generate(tu);
```

## Testing

Comprehensive unit tests are provided in `tests/unit/codegen/` that verify:
- Component instantiation and basic functionality
- Type mapping correctness
- Symbol table scoping behavior
- Memory allocation and string interning
- Function type deduplication

## Phase Implementation Status

All five lowering phases are complete; codegen produces validated `WasmModule`s
for the full C17 subset described in `docs/lowering-plan.md`.

### Phase 1 - Scalar Foundation (Complete)
- Basic type mapping and memory model
- Symbol table with scope management
- Function code generation skeleton
- Module generation with proper memory setup

### Phase 2 - Memory and Aggregates (Complete)
- Address-taken analysis
- Shadow stack management
- Struct/union layout support
- Pointer and address expression handling (tagged-pointer cross-memory deref)

### Phase 3 - Control Flow Completeness (Complete)
- Break/continue support
- Switch statement handling (dense `br_table` and sparse `if`/`else`)
- Short-circuit evaluation
- Ternary operator support

### Phase 4 - Advanced Features (Complete)
- Function pointers via tagged-i64 funcref-table slots + `call_indirect`
- Static local variables
- Arbitrary `goto` lowered through a dispatch loop (forward, backward, and
  non-local jumps), superseding the original forward-only restriction

### Phase 5 - Robustness (Complete)
- Comprehensive diagnostics on unimplemented paths
- BSS zero-initialization
- Integration testing suite

## Usage Example

To compile a C file to WebAssembly:

```bash
./wvmcc input.c -o output.wasm
```

The resulting WebAssembly module will contain properly generated code with:
- Correct function signatures and types
- Proper memory layout and access patterns
- Valid Wasm64 instructions for all C constructs

## Validation

All generated modules are validated using `WasmVM::module_validate()` to ensure they meet WebAssembly specification requirements. The pipeline passes all existing parser and semantic unit tests while adding full code generation capabilities.