/* 6.7.9_static_nested_designator_then_positional.c — LANG-6.7.9-11 (#183). Verify=exit.
 * File-scope initializers. 6.7.9p17: after a nested designator (`.m.n`,
 * `[i][j]`), an undesignated value initializes the subobject after the
 * designated one inside the same member or element, then continues outward,
 * as block scope does since #182. R1-R6 were rejected before #183; R7-R8
 * already worked and guard against a regression. Each row is its declaration
 * line plus its check line in main. */
struct In { int x, y; };
struct Out { struct In in; int z; };
struct A { struct In p[2]; int z; };

static struct Out r1 = { .in.x = 1, 2 };             /* R1 struct member */
static int r2[2][2] = { [0][1] = 1, 2 };             /* R2 array element */
static int r3[2][2] = { [0][1] = 1, 2, 3 };          /* R3 continues into the next element */
static struct A r4 = { .p[0].y = 1, 2, 3 };          /* R4 array of structs inside a struct */
static struct A r5 = { .p[1].x = 1, 2 };             /* R5 */
static struct Out r6 = { .in.x = 1, {2} };           /* R6 braced value after the designator */
static struct Out r7 = { .in.y = 5, .in.x = 1 };     /* R7 */
static int r8[2][2] = { [1][0] = 7 };                /* R8 */

int main(void) {
    if (r1.in.x != 1 || r1.in.y != 2 || r1.z != 0) return 1;                        /* R1 */
    if (r2[0][1] != 1 || r2[1][0] != 2 || r2[1][1] != 0) return 2;                  /* R2 */
    if (r3[1][0] != 2 || r3[1][1] != 3) return 3;                                   /* R3 */
    if (r4.p[0].y != 1 || r4.p[1].x != 2 || r4.p[1].y != 3) return 4;               /* R4 */
    if (r5.p[1].x != 1 || r5.p[1].y != 2 || r5.z != 0) return 5;                    /* R5 */
    if (r6.in.x != 1 || r6.in.y != 2) return 6;                                     /* R6 */
    if (r7.in.x != 1 || r7.in.y != 5) return 7;                                     /* R7 */
    if (r8[1][0] != 7 || r8[0][0] != 0) return 8;                                   /* R8 */
    return 0;
}
