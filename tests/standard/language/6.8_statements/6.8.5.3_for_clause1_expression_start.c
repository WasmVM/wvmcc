/* LANG-6.8.5.3-01 (#210) — clause-1 of a for statement may be any expression
 * (6.8.5.3p1); how it starts is not restricted. Rows 1-7 start with a token
 * that is neither a keyword nor an identifier; rows 8-9 are controls (an
 * identifier, and an empty clause-1). Each row counts its iterations and
 * returns the count; main returns the row number of the first wrong one. */

static int a[1];

static int r1(void) { int n = 0, k = 0; for ((void)n; n < 3; n++) k++; return k; }        /* cast */
static int r2(void) { int n = 7, k = 0; for ((n) = 0; n < 3; n++) k++; return k; }        /* parenthesized lvalue */
static int r3(void) { int n = 7, k = 0; for ((n = 0); n < 3; n++) k++; return k; }        /* parenthesized expression */
static int r4(void) { int n = -1, k = 0; for (++n; n < 3; n++) k++; return k; }           /* prefix ++ */
static int r5(void) { int *p = a, k = 0; a[0] = 7; for (*p = 0; a[0] < 3; a[0]++) k++; return k; } /* unary * */
static int r6(void) { int n = 0, k = 0; for (0; n < 3; n++) k++; return k; }              /* constant */
static int r7(void) { int n = 0, k = 0; for (-n; n < 3; n++) k++; return k; }             /* unary - */
static int r8(void) { int n = 7, k = 0; for (n = 0; n < 3; n++) k++; return k; }          /* control: identifier */
static int r9(void) { int n = 0, k = 0; for (; n < 3; n++) k++; return k; }               /* control: empty */

int main(void)
{
    if (r1() != 3) return 1;
    if (r2() != 3) return 2;
    if (r3() != 3) return 3;
    if (r4() != 3) return 4;
    if (r5() != 3) return 5;
    if (r6() != 3) return 6;
    if (r7() != 3) return 7;
    if (r8() != 3) return 8;
    if (r9() != 3) return 9;
    return 0;
}
