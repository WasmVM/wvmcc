/* LANG-6.9.1-05 (#296) — a bound of a variably modified parameter that is not
 * greater than zero traps on entry (6.7.6.2p5), except the outermost one;
 * so does a parameter type of more than 2^60 bytes (#295 D13). Each row traps
 * before `return 0`.
 *   1  `int a[n][m]` with m = 0
 *   2  `int a[n][m]` with the inner bound n * 2 = -2
 *   3  `int a[n][n][n]` with n = 2^33 + 1: `*a`, 4 * n * n bytes, is past 2^60 */
#if ROW == 1
static int f(int n, int m, int a[n][m]) { return (int)sizeof *a; }
int main(void) { int x[1][1]; f(1, 0, x); return 0; }
#elif ROW == 2
static int f(int n, int a[n][n * 2]) { return (int)sizeof *a; }
int main(void) { int x[1][1]; f(-1, x); return 0; }
#elif ROW == 3
static long f(long n, int a[n][n][n]) { return (long)sizeof *a; }
int main(void) { int x[1][1][1]; f(4294967296L * 2 + 1, x); return 0; }
#endif
