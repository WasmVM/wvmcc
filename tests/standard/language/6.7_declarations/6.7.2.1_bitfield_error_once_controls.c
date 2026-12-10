/* 6.7.2.1_bitfield_error_once_controls.c — LANG-6.7.2.1-05 (#252).
 * Verify=exit 0. Valid bit-fields in a struct named by several
 * declarations, at file scope and at block scope: no diagnostic, and each
 * bit-field keeps its value. */
struct B { int f : 3; unsigned g : 32; _Bool h : 1; int : 0; long l : 64; };
struct B x; struct B y;
int main(void) {
    struct B z; struct B w;
    x.f = 1; y.g = 2u; z.h = 1; w.l = 4;
    return (x.f + (int)y.g + z.h + (int)w.l == 8) ? 0 : 1;
}
