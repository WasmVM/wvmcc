// M2-1: <stddef.h>.
#ifndef _WVMCC_STDDEF_H
#define _WVMCC_STDDEF_H

// Types, as 7.19p2 requires, not macros: a block-scope object may then be
// named size_t, ptrdiff_t or wchar_t (7.1.3 reserves them only at file scope).
typedef unsigned long size_t;     // wasm64: 8 bytes (matches sizeof(void*))
typedef long ptrdiff_t;
typedef int wchar_t;              // placeholder — wvmcc has no wide-char support

#define NULL ((void*)0)

// max_align_t: a type whose alignment is the greatest fundamental alignment
// (6.2.8, 7.19). Per docs/spec.md that is 8 (both `long long` and `long double`
// — which aliases `double` — are 8-aligned).
typedef struct { long long __max_align_ll; long double __max_align_ld; } max_align_t;

// `offsetof` yields a size_t integer *constant* (7.19), so it must be usable in
// an ICE (_Static_assert, case labels, array bounds). wvmcc's `__builtin_offsetof`
// computes the offset at translation time directly from the type's layout — the
// old `((size_t)&(((T*)0)->m))` trick is not an ICE (6.6p6: a pointer cast /
// address is not an integer-constant-expression operand).
#define offsetof(T, m) __builtin_offsetof(T, m)

#endif // _WVMCC_STDDEF_H
