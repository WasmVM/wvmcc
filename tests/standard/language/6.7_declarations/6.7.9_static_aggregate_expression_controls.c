/* 6.7.9_static_aggregate_expression_controls.c — LANG-6.7.9-04 (#248).
 * Verify=exit. Controls for 6.7.9_static_aggregate_expression.c: braced
 * initializers of static struct and union objects, a union member filled by
 * brace elision, and automatic objects initialized from an expression of
 * struct or union type (6.7.9p13) stay accepted, with host cc's values. */
struct S { int a; double b; };
union U { int i; double d; };
struct W { union U u; int x; };
static const struct S g = { 7, 8.5 };
static const union U gu = { 3 };

static union U f1 = { 4 };                       /* R1 file-scope union, braced */
static struct W f2 = { 5, 6 };                   /* R2 union member by brace elision */

int main(void) {
    static struct S b1 = { 1, 2.5 };             /* R3 block static struct, braced */
    static union U b2 = { .d = 1.5 };            /* R4 block static union, braced */
    static struct W b3 = { 8, 9 };               /* R5 brace elision at block scope */
    struct S a1 = g;                             /* R6 automatic struct from an object */
    union U a2 = (union U){ 3 };                 /* R7 automatic union from a compound literal */
    struct S a3 = 1 ? g : g;                     /* R8 automatic struct from a conditional */
    if (f1.i != 4) return 1;
    if (f2.u.i != 5 || f2.x != 6) return 2;
    if (b1.a != 1 || b1.b != 2.5) return 3;
    if (b2.d != 1.5) return 4;
    if (b3.u.i != 8 || b3.x != 9) return 5;
    if (a1.a != 7 || a1.b != 8.5) return 6;
    if (a2.i != 3) return 7;
    if (a3.a != 7 || a3.b != 8.5) return 8;
    if (gu.i != 3) return 9;
    return 0;
}
