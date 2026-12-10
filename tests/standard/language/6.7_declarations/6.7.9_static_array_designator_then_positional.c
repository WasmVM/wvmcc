/* 6.7.9_static_array_designator_then_positional.c — LANG-6.7.9-11 (#194). Verify=exit.
 * File-scope initializers. 6.7.9p17: after an array designator, an
 * undesignated value initializes the element that follows the designated
 * one. The member-designator rows are in
 * 6.7.9_static_designated_then_positional.c. Both rows already gave these
 * values before #194; they guard the array side of the same rule. The
 * expected values are host cc's (Apple clang, -std=c17). */
struct A { int k; int arr[3]; int z; };

static int r1[5] = { [1] = 7, 8, 9 };              /* R1 array designator, then two values */
static struct A r2 = { .arr = { [1] = 7, 8 } };    /* R2 the same inside an array member */

int main(void) {
    if (r1[0] != 0 || r1[1] != 7 || r1[2] != 8 || r1[3] != 9 || r1[4] != 0) return 1;  /* R1 */
    if (r2.k != 0 || r2.arr[0] != 0 || r2.arr[1] != 7 || r2.arr[2] != 8 || r2.z != 0)
        return 2;                                                                  /* R2 */
    return 0;
}
