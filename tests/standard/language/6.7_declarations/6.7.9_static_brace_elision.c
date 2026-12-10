/* 6.7.9_static_brace_elision.c — LANG-6.7.9-10 (#183). Verify=exit.
 * File-scope initializers. 6.7.9p20: a subaggregate whose initializer does not
 * begin with a left brace takes only as many initializers as it has members or
 * elements; the rest go to the next member of the enclosing aggregate. R1-R4
 * failed before #183; R5-R6 already worked and guard against a regression.
 * Each row is its declaration line plus its check line in main. */
struct In { int x, y; };
struct Out { struct In in; int z; };

static struct Out g = { 1, 2, 3 };            /* R1 struct in struct */
static int m[2][2] = { 1, 2, 3, 4 };          /* R2 two-dimensional array */
static struct In a[2] = { 5, 6, 7, 8 };       /* R3 array of structs */
static int u[][2] = { 1, 2, 3 };              /* R4 unknown size, sized by the elided rows */
static struct Out gb = { { 1, 2 }, 3 };       /* R5 */
static int mb[2][2] = { { 1, 2 }, { 3, 4 } }; /* R6 */

int main(void) {
    if (g.in.x != 1 || g.in.y != 2 || g.z != 3) return 1;                               /* R1 */
    if (m[0][0] != 1 || m[0][1] != 2 || m[1][0] != 3 || m[1][1] != 4) return 2;         /* R2 */
    if (a[0].x != 5 || a[0].y != 6 || a[1].x != 7 || a[1].y != 8) return 3;             /* R3 */
    if (sizeof u != 4 * sizeof(int) || u[1][0] != 3 || u[1][1] != 0) return 4;         /* R4 */
    if (gb.in.x != 1 || gb.in.y != 2 || gb.z != 3) return 5;                            /* R5 */
    if (mb[0][0] != 1 || mb[0][1] != 2 || mb[1][0] != 3 || mb[1][1] != 4) return 6;     /* R6 */
    return 0;
}
