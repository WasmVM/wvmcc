/* 6.7.2.1_anonymous_member_init_static.c — LANG-6.7.2.1-09 (#197). Verify=exit.
 * File-scope initializers. An anonymous struct or union member takes one
 * position in declaration order (6.7.2.1p13, 6.7.9p17), and a designator may
 * name a member inside it. R1-R9 and R13 were rejected or placed values
 * wrongly before #197; R13, a string literal for a character array member,
 * also guards that it is not taken for brace elision. R10-R12 already worked
 * and guard against a regression. Brace elision into the anonymous member
 * is covered by 6.7.2.1_anonymous_member_init_elision.c. Each row is its
 * declaration line plus its check line in main. */
struct E { int a; struct { int p, q; }; int z; };
struct F { struct { int p, q; }; int z; };
struct G { int a; int z; union { int u; long w; }; };
struct H { int a; struct { int p; struct { int r, s; }; }; int z; };
union V { struct { int p, q; }; long l; };
struct O { struct E e; int k; };

static struct E r1 = { 1, { 2, 3 }, 4 };          /* R1 braced anonymous member in the middle */
static struct E r2 = { .p = 5, .z = 6 };          /* R2 designator inside the anonymous member */
static struct G r3 = { .u = 9 };                  /* R3 anonymous union */
static struct G r4 = { 1, 2, { 3 } };             /* R4 braced anonymous union last */
static struct F r5 = { { 1, 2 }, 3 };             /* R5 braced anonymous member first */
static struct H r6 = { 1, { 2, { 3, 4 } }, 5 };   /* R6 nested anonymous members */
static struct H r7 = { .s = 4, .z = 5 };          /* R7 designator two anonymous levels down */
static union V r8 = { { 1, 2 } };                 /* R8 a union whose first member is anonymous */
static struct O r9 = { { 1, { 2, 3 }, 4 }, 5 };   /* R9 inside an enclosing struct */
static union V r10 = { .l = 7 };                  /* R10 */
static struct E r11 = { .z = 1, .a = 2 };         /* R11 */
static struct E r12 = { 1 };                      /* R12 */
struct T { char s[4]; struct { int p; }; };
static struct T r13 = { "abc", { 3 } };          /* R13 */

int main(void) {
    if (r1.p != 2 || r1.q != 3 || r1.z != 4) return 1;                  /* R1 */
    if (r2.a != 0 || r2.p != 5 || r2.z != 6) return 2;                  /* R2 */
    if (r3.u != 9) return 3;                                            /* R3 */
    if (r4.a != 1 || r4.z != 2 || r4.u != 3) return 4;                  /* R4 */
    if (r5.p != 1 || r5.q != 2 || r5.z != 3) return 5;                  /* R5 */
    if (r6.p != 2 || r6.r != 3 || r6.s != 4 || r6.z != 5) return 6;     /* R6 */
    if (r7.s != 4 || r7.z != 5) return 7;                               /* R7 */
    if (r8.p != 1 || r8.q != 2) return 8;                               /* R8 */
    if (r9.e.p != 2 || r9.e.z != 4 || r9.k != 5) return 9;             /* R9 */
    if (r10.l != 7) return 10;                                          /* R10 */
    if (r11.z != 1 || r11.a != 2) return 11;                            /* R11 */
    if (r12.a != 1 || r12.p != 0 || r12.z != 0) return 12;              /* R12 */
    if (r13.s[1] != 'b' || r13.p != 3) return 13;                       /* R13 */
    return 0;
}
