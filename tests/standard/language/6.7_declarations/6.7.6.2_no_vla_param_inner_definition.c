/* #173 (R5) — in a parameter, a variable bound on any dimension but the
 * outermost survives adjustment, so the parameter's type is variably modified.
 * Before #173 this definition compiled with no diagnostic and indexed with a
 * wrong stride; #173 rejected it; since #296 its bounds are evaluated on entry
 * (6.9.1p10) and a[1][2] is 5. (Until #296 the call read at(2, 3, g, 1, 1),
 * whose C17 value is 4, not 5; the test was compile-fail and never ran.) */
static int at(int n, int m, int a[n][m], int i, int j) { return a[i][j]; }
int main(void) { int g[2][3] = {{0, 1, 2}, {3, 4, 5}}; return at(2, 3, g, 1, 2) == 5 ? 0 : 1; }
