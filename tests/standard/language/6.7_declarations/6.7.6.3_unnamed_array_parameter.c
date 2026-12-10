/* 6.7.6.3_unnamed_array_parameter.c — LANG-6.7.6.3-08 (#191). Verify=exit.
 * 6.7.6.3p6, p7: in a prototype a parameter may have an abstract declarator,
 * and an array parameter, named or not, is adjusted to a pointer qualified by
 * the type qualifiers inside its brackets. Each row declares the function
 * with an unnamed array parameter, defines it with a named one, and calls it
 * through the prototype. R1-R7 failed before #191; R8-R9 (named, pointer)
 * already worked. One row per line. */
static int r1(int [1]);                  static int r1(int a[1]) { return a[0]; }                    /* R1 */
static int r2(int []);                   static int r2(int a[]) { return a[1]; }                     /* R2 */
static int r3(int [static 1]);           static int r3(int a[static 1]) { return a[0] + 1; }         /* R3 */
static int r4(int [const 1]);            static int r4(int a[const 1]) { return a[0] + 2; }          /* R4 */
static int r5(int [restrict static 1]);  static int r5(int a[restrict static 1]) { return a[0] + 3; } /* R5 */
static int r6(const int [static const 2]); static int r6(const int a[static const 2]) { return a[0] + a[1]; } /* R6 */
static int r7(int [][2]);                static int r7(int a[][2]) { return a[1][0]; }               /* R7 */
static int r8(int a[1]);                 static int r8(int a[1]) { return a[0] + 4; }                /* R8 */
static int r9(int *);                    static int r9(int a[1]) { return a[0] + 5; }                /* R9 */

int main(void) {
    int v[2] = { 10, 20 };
    int m[2][2] = { { 1, 2 }, { 3, 4 } };
    if (r1(v) != 10) return 1;   /* R1 */
    if (r2(v) != 20) return 2;   /* R2 */
    if (r3(v) != 11) return 3;   /* R3 */
    if (r4(v) != 12) return 4;   /* R4 */
    if (r5(v) != 13) return 5;   /* R5 */
    if (r6(v) != 30) return 6;   /* R6 */
    if (r7(m) != 3) return 7;    /* R7 */
    if (r8(v) != 14) return 8;   /* R8 */
    if (r9(v) != 15) return 9;   /* R9 */
    return 0;
}
