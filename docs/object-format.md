# wvmcc object file format: `reloc.DATASYM`, `wvmcc.frames`, `wvmcc.signatures`

A wvmcc object file (the output of `wvmcc -c`, and each member of a
`wasmvm-ar` archive) is a WebAssembly module followed by custom sections
that the linker reads. This document describes the `reloc.DATASYM`,
`wvmcc.frames` and `wvmcc.signatures` sections. Each one's layout is stable: a linker must keep reading every version
listed here, and a change in layout or meaning gets a new version number.

## Purpose

A file-scope initializer may take the address of an object that the
translation unit only declares and another input defines:

```c
extern int v;
int *p = &v;          /* also &a[1], &s.m, an array name, a + 2 */
```

The address is known only when the inputs are linked. The compiler writes
the part it knows (the offset into the object, the *addend*) into the data
segment, and records the site in `reloc.DATASYM`; the linker adds the
object's address.

## Layout

A custom section (section id 0) named `reloc.DATASYM`. All integers are
unsigned LEB128.

| Field | Type | Meaning |
|---|---|---|
| `version` | varuint32 | `1` |
| `count` | varuint32 | number of entries |
| entries | `count` × entry | |

Each entry:

| Field | Type | Meaning |
|---|---|---|
| `data_index` | varuint32 | index of the data segment in the module's data section |
| `byte_offset` | varuint32 | offset of the site within that segment's bytes |
| `name_len` | varuint32 | length of `name` in bytes |
| `name` | bytes | the object's name, UTF-8, as it appears in C |

The 8 bytes at `byte_offset` in segment `data_index` are a little-endian
64-bit integer: the addend.

The section is present only when there is at least one entry. An object
file without it has no such sites.

## Linking

After every input is merged, archive members included, and each input's
data has been placed, the linker adds to each site the address of the
object `name`: the value of the global that the defining input exports
under that name (each object with external linkage has one, holding its
address). If no input defines `name`, linking fails with
`undefined reference to 'env.<name>'`.

A site listed here is not also listed in `reloc.DATAPTR`.

A linker that reads a `version` other than 1, or a section that ends
before its entries do, refuses the object.

## Versions

| Version | Change |
|---|---|
| 1 | First version. |

# `wvmcc.frames` (wvmcc#344)

## Purpose

The wasm optimizer promotes a shadow-stack frame object to locals, and
removes frame stores nothing reads, only for a function whose frame is
declared to it (codegen.md, "The shadow stack and the optimizer"). Each
translation unit is optimized with its frames when it is compiled; the
linked module is optimized again, and inlining across translation units
happens only then. This section carries each function's frame from the
object to that run. A function can have several frames: its own and one
for each body the optimizer inlined into it.

## Layout

A custom section (section id 0) named `wvmcc.frames`. All integers are
unsigned LEB128.

| Field | Type | Meaning |
|---|---|---|
| `version` | varuint32 | `1` |
| `count` | varuint32 | number of entries |
| entries | `count` × entry | |

Each entry, one per frame (a function with several frames has one entry
for each, with the same `func_index`):

| Field | Type | Meaning |
|---|---|---|
| `func_index` | varuint32 | the function's index among the module's defined functions (imports not counted) |
| `frame_pointer` | varuint32 | the local holding its frame pointer (parameters counted) |
| `frame_size` | varuint64 | the frame's size in bytes |
| `object_count` | varuint32 | number of objects |
| objects | `object_count` × (`offset` varuint64, `size` varuint64) | each frame object, from the frame pointer |

The frames are those of the module as written: after `-c` optimizes it,
the indices are the ones the optimizer left (its `Result::memories`), and a
frame whose function or frame pointer the optimizer removed is not listed.
An object of size 0 may be listed; it has no bytes to keep.

The section is present only when there is at least one entry. An object
file without it has no frames, and links as before.

## Linking

The linker gives each entry the position its function takes in the linked
module, keeping every entry of a function; the function's locals keep their
indices, so `frame_pointer` does too. When it optimizes the linked module it declares mem[1] as the shadow
stack with these frames. It first checks each one, as the compiler checks
its own: `frame_pointer` is an `i64` local of the function, not a
parameter, every object lies inside `frame_size`, and no two entries of
one function name the same `frame_pointer`. A frame that does
not fit is a link error naming the object.

A TU linked straight from source hands the linker the same entries in
memory, without writing the section.

A linker that reads a `version` other than 1, or a section that ends
before its entries do, refuses the object.

## Versions

| Version | Change |
|---|---|
| 1 | First version. |

# `wvmcc.signatures`

## Purpose

A module's function types say only `i32`, `i64`, `f32`, `f64`: a C
`const char *`, a `void *`, a `long` and a function pointer are all `i64`.
A tool that generates bindings between the module and another language
needs the C types. This section carries them for the functions the source
marks with `__attribute__((wvmcc_signature))`, and nothing else. wvmcc
does not use it.

Unlike the other sections here it is not only in objects: `-c` objects,
`-ffreestanding` modules and linked modules all carry it, so a tool can read
it from whichever it is given.

## Marking a function

* On a **definition**, `wvmcc_signature` describes the function under the
  name it is exported as, so the definition also needs `export_name("…")`
  or `visibility("default")`. Without one it is an error.
* On a **declaration** (no body), it describes a function another input
  defines, under its C name. A `static` declaration is an error.
* A pointer and a length that belong together are named with GCC's
  `access(mode, ref-index, size-index)`, parameters counted from 1. The
  pointer must be a data pointer and the length an integer, or it is an
  error. The mode is not recorded.

## Layout

A custom section (section id 0) named `wvmcc.signatures`. Integers are
unsigned LEB128.

| Field | Type | Meaning |
|---|---|---|
| `version` | varuint32 | `1` |
| `count` | varuint32 | number of entries |
| entries | `count` × entry | in source order, translation units in link order |

Each entry:

| Field | Type | Meaning |
|---|---|---|
| `kind` | byte | `0` defined here and exported; `1` declared here, defined elsewhere |
| `name` | varuint32 length + bytes | kind 0: the export name; kind 1: the C name |
| `signature` | varuint32 length + bytes | ASCII, grammar below |

The section is present only when there is at least one entry.

## Signature grammar

```
signature := type "(" [ type { "," type } ] [ "," ] [ "..." ] ")" { "@" ref ":" size }
type      := "v" | "b" | ("i" | "u") ("8" | "16" | "32" | "64") | "f32" | "f64"
           | "s" | "p" | "F" signature | "?"
```

| Spelling | C type |
|---|---|
| `v` | `void` (return type only) |
| `b` | `_Bool` |
| `i8` … `u64` | an integer of that width, `i` signed, `u` unsigned; an enum is `i32` |
| `f32`, `f64` | `float`, `double` (`long double` is `f64`) |
| `s` | a pointer to, or an array parameter of, a `char` type (qualifiers ignored) |
| `p` | any other data pointer or array parameter |
| `F…` | a pointer to a function, followed by that function's signature |
| `?` | anything else (a struct or union by value, a complex type) |

The first `type` is the return type. `...` marks a variadic function. Each
`@ref:size` is one `access` attribute, in source order. For example,
`int f(const char *text, void *buf, unsigned long len, int (*cb)(int))`
with `access(read_write, 2, 3)` is `i32(s,p,u64,Fi32(i32))@2:3`.

## Linking

The linker writes the entries of every translation unit it is given as a
source or an object, in link order, into the linked module's section
unchanged. Archive members contribute none.

A linker that reads a `version` other than 1, a `kind` other than 0 or 1, or
a section that ends before its entries do, refuses the object.

## Versions

| Version | Change |
|---|---|
| 1 | First version. |
