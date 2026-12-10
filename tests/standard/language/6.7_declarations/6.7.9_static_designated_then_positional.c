/* 6.7.9_static_designated_then_positional.c — LANG-6.7.9-11 (#194). Verify=exit.
 * File-scope initializers. 6.7.9p17: after a designated member, an
 * undesignated value initializes the member that follows it. R1 and R2 were
 * rejected before #194 ("invalid initializer for struct/union"); R3 alone
 * already compiled with these values and is a control. R2 was row 4 of
 * 6.7.9_static_nested_then_positional_rejected.c (#183). Each row is its
 * declaration line plus its check line in main. The array-designator rows are
 * in 6.7.9_static_array_designator_then_positional.c. */
struct In { int x, y; };
struct Out { struct In in; int z; };
struct T { int a, b, c; };

static struct Out r1 = { .in = { 1, 2 }, 3 };   /* R1 braced member, then the next one */
static struct Out r2 = { .in.x = 1, 2, 3 };     /* R2 nested designator, continuing into z */
static struct T r3 = { .b = 2, 3 };             /* R3 a middle member, then the last one */

int main(void) {
    if (r1.in.x != 1 || r1.in.y != 2 || r1.z != 3) return 1;           /* R1 */
    if (r2.in.x != 1 || r2.in.y != 2 || r2.z != 3) return 2;           /* R2 */
    if (r3.a != 0 || r3.b != 2 || r3.c != 3) return 3;                 /* R3 */
    return 0;
}
