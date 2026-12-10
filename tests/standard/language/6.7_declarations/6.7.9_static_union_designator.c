/* 6.7.9_static_union_designator.c — LANG-6.7.9-11 (#196). Verify=exit.
 * File-scope initializers. 6.7.9p7, p17: a designator may name any member of
 * a union, and that member is initialized; without one, the first named
 * member is. R1-R3 and R8 failed before #196 (a wrong value or a
 * rejection); R4-R7, R9 and R10 already worked and guard against a
 * regression. Each row is its declaration line plus its check line in main. */
struct In { int x, y; };
union U { int a; struct In in; };
union W { int a; long b; };
union V { struct { int p, q; }; long l; };
struct S { int k; union U u; };

static union U r1 = { .in.y = 4 };        /* R1 designator chain into a later member */
static union U r2 = { .in = { 0, 4 } };   /* R2 braced list for a later member */
static union W r3 = { .b = 5 };           /* R3 scalar later member */
static union V r4 = { .l = 7 };           /* R4 the first named member after an anonymous one */
static union U r5 = { 3 };                /* R5 no designator: the first member */
static union U r6 = { .a = 3 };           /* R6 */
static struct S r8 = { 1, { .in.y = 4 } };  /* R8 a union member of a struct, braced */
static struct S r9 = { .u.in.y = 4 };       /* R9 the same through a designator chain */
static union W r10[2] = { [1].b = 5 };      /* R10 an element of an array of unions */

int main(void) {
    union U r7 = { .in.y = 4 };                       /* R7 block scope */
    if (r1.in.y != 4) return 1;                       /* R1 */
    if (r2.in.x != 0 || r2.in.y != 4) return 2;       /* R2 */
    if (r3.b != 5) return 3;                          /* R3 */
    if (r4.l != 7) return 4;                          /* R4 */
    if (r5.a != 3) return 5;                          /* R5 */
    if (r6.a != 3) return 6;                          /* R6 */
    if (r7.in.y != 4) return 7;                       /* R7 */
    if (r8.k != 1 || r8.u.in.y != 4) return 8;        /* R8 */
    if (r9.u.in.y != 4) return 9;                     /* R9 */
    if (r10[1].b != 5 || r10[0].b != 0) return 10;    /* R10 */
    return 0;
}
