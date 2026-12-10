/* LANG-6.2.8-03 — 6.2.8p1 (with 6.7.5 _Alignas): an _Alignas specifier may
 * request a stricter (larger) alignment for an object than its type's natural
 * alignment. A struct whose member carries that _Alignas must report the
 * requested value through _Alignof(struct ...). (_Alignof of an object is not
 * C17, #258.) Verify=static-assert (freestanding).
 *
 * A char naturally has alignment 1; _Alignas(8) makes it alignment 8. _Alignas
 * may also borrow another type's alignment via _Alignas(type-name). It must not
 * weaken an alignment, so the effective alignment is the requested stricter one.
 *
 * Compile-only; a held assertion = pass. */

/* An object may request a stricter alignment. */
_Alignas(8) static char c8;
_Alignas(double) static char cd;

/* A char member over-aligned to 8 makes its struct report alignment 8. */
struct c8s { _Alignas(8) char c; };
_Static_assert(_Alignof(struct c8s) == 8, "_Alignas(8) char has alignment 8");

/* _Alignas(type-name) borrows that type's alignment. */
struct cds { _Alignas(double) char c; };
_Static_assert(_Alignof(struct cds) == _Alignof(double),
               "_Alignas(double) char aligns like double");

/* The requested alignment is strictly greater than the natural one here. */
_Static_assert(_Alignof(struct c8s) > _Alignof(char), "_Alignas made it stricter");
