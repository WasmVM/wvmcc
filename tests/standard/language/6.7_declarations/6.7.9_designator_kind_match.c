/* 6.7.9_designator_kind_match.c — LANG-6.7.9-11 (#195, #214). Verify=exit.
 * Controls for 6.7.9_designator_kind_mismatch.c: designators whose kind fits
 * the current object stay accepted and place their values, at file scope and
 * at block scope. */
struct In { int x, y; };
struct Out { struct In in; int z; };
struct A { int arr[2]; };

static int f1[3] = { [1] = 5 };                 /* R1 [n] on an array */
static struct Out f2 = { .in.x = 6 };           /* R2 .m.n */
static struct A f3 = { .arr[1] = 7 };           /* R3 .m[n] */

int main(void) {
    int b1[3] = { [1] = 5 };
    struct Out b2 = { .in.x = 6 };
    struct A b3 = { .arr[1] = 7 };
    if (f1[1] != 5 || b1[1] != 5 || f1[0] != 0 || b1[0] != 0) return 1;      /* R1 */
    if (f2.in.x != 6 || b2.in.x != 6 || f2.z != 0 || b2.z != 0) return 2;    /* R2 */
    if (f3.arr[1] != 7 || b3.arr[1] != 7 || f3.arr[0] != 0 || b3.arr[0] != 0) return 3; /* R3 */
    return 0;
}
