/* 6.7.9_static_designated_twice.c — LANG-6.7.9-11 (#225). Verify=exit.
 * File-scope initializers. 6.7.9p17-p19: several designated clauses may
 * initialize the same member or element, so a list may have more clauses than
 * the aggregate has members. R1-R5 were rejected before #225 ("excess elements
 * in initializer": the clauses were counted, not placed); C1-C4 are controls
 * that already compiled. Expected values are host cc's (Apple clang, -std=c17).
 * R5 and C3 also get host cc's "initializer overrides prior initialization"
 * warning: in R5, 5 is the next value after [0] = { 2, 3 }, which is a[1].p
 * (6.7.9p17, p20); in C3, 9 is the next value after .s.p, which is s.q. */
struct S { int p; int q; };
struct N { int k; struct S s; };

static struct N r1 = { .s.q = 3, .s.p = 2, .k = 1 };                    /* R1 (#225) */
static struct S r2[2] = { [1].q = 4, [1].p = 1, [0] = { 2, 3 } };       /* R2 (#225) */
static struct N r3 = { .k = 1, .s.q = 3, .s.p = 2 };                    /* R3 */
static struct N r4 = { .s.p = 2, .s.q = 3, .k = 1 };                    /* R4 */
static struct S r5[2] = { [1].q = 4, [1].p = 1, [0] = { 2, 3 }, 5 };    /* R5 */
static struct N c1 = { .s.q = 3, .s.p = 2 };                            /* C1 */
static struct N c2 = { .s.q = 3, .k = 1 };                              /* C2 */
static struct N c3 = { .s.q = 3, .s.p = 2, 9 };                         /* C3 */
static struct S c4[2] = { [1].q = 4, [0] = { 2, 3 } };                  /* C4 */

int main(void) {
    if (r1.k != 1 || r1.s.p != 2 || r1.s.q != 3) return 1;
    if (r2[0].p != 2 || r2[0].q != 3 || r2[1].p != 1 || r2[1].q != 4) return 2;
    if (r3.k != 1 || r3.s.p != 2 || r3.s.q != 3) return 3;
    if (r4.k != 1 || r4.s.p != 2 || r4.s.q != 3) return 4;
    if (r5[0].p != 2 || r5[0].q != 3 || r5[1].p != 5 || r5[1].q != 4) return 5;
    if (c1.k != 0 || c1.s.p != 2 || c1.s.q != 3) return 6;
    if (c2.k != 1 || c2.s.p != 0 || c2.s.q != 3) return 7;
    if (c3.k != 0 || c3.s.p != 2 || c3.s.q != 9) return 8;
    if (c4[0].p != 2 || c4[0].q != 3 || c4[1].p != 0 || c4[1].q != 4) return 9;
    return 0;
}
