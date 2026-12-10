/* 6.7.6.3_param_array_qualifiers_static.c — LANG-6.7.6.3-07 (#174 d). Verify=exit.
 * 6.7.6p1 / 6.7.6.2p1: in a parameter's outermost array declarator, `static`
 * may come before or after the type-qualifier list:
 *   [ static type-qualifier-list(opt) assignment-expression ]
 *   [ type-qualifier-list static assignment-expression ]
 * and the parameter is adjusted to a pointer qualified with that list
 * (6.7.6.3p7). R1-R3 failed before #174 (d); R4-R7 already compiled and
 * guard against a regression. One row per line. */
static int r1(int a[restrict static 1]) { return a[0]; }                   /* R1 */
static int r2(const int a[const static 3]) { return a[0] + a[1] + a[2]; }  /* R2 */
static int r3(int a[volatile restrict static 2]) { return a[1]; }          /* R3 */
static int r4(const int a[static 3]) { return a[2]; }                      /* R4 */
static int r5(int a[const 2]) { return a[0]; }                             /* R5 */
static int r6(int a[static const 1]) { return a[0]; }                      /* R6 */
static int r7(int a[restrict 1]) { return a[0] + 1; }                      /* R7 */

int main(void) {
    int v[3] = { 1, 2, 4 };
    if (r1(v) != 1) return 1;   /* R1 */
    if (r2(v) != 7) return 2;   /* R2 */
    if (r3(v) != 2) return 3;   /* R3 */
    if (r4(v) != 4) return 4;   /* R4 */
    if (r5(v) != 1) return 5;   /* R5 */
    if (r6(v) != 1) return 6;   /* R6 */
    if (r7(v) != 2) return 7;   /* R7 */
    return 0;
}
