/* LANG-6.9.1-05, LANG-6.7.6.2-03 (#296) — variably modified parameters in
 * function definitions. On entry, the bounds of each parameter whose adjusted
 * type is variably modified are evaluated, in parameter order and outer first
 * (6.9.1p10), the outermost one too, and never again; a parameter whose
 * adjusted type is not variably modified (`int a[n]`, `int a[g()]`) has none
 * evaluated. Indexing, pointer arithmetic and `sizeof` use the run-time sizes,
 * which keep their entry values when a bound's variables change (6.7.6.2p5).
 * A parameter's outermost bound is evaluated for its side effects only, so it
 * may be 0. C17 6.7.6.3 EXAMPLES 4 and 5 are rows a04 and a05. Exit code: the
 * number of the first failed row. */
#include <setjmp.h>

static int lg, called;
static int g(int k, int v) { lg = lg * 5 + k; return v; }
static int cnt(int v) { called++; return v; }

static int a01(int n, int m, int a[n][m]) { return a[1][2] + (int)sizeof *a + (int)sizeof a; }
static int a02(int n, int (*p)[n]) { p++; return p[1][2] + (int)sizeof *p; }
static int a03(int n, int m, int k, int a[n][m][k]) {
    return a[1][2][3] + (int)(sizeof a[0] / sizeof a[0][0][0]);
}

void addscalar(int n, int m, double a[n][n*m+300], double x);
void addscalar(int n, int m, double a[n][n*m+300], double x) {
    for (int i = 0; i < n; i++)
        for (int j = 0, k = n*m+300; j < k; j++)
            a[i][j] += x;   /* a is a pointer to a VLA with n*m+300 elements */
}

double maximum(int n, int m, double a[n][m]);
double maximum(int n, int m, double a[*][*]);
double maximum(int n, int m, double a[ ][*]);
double maximum(int n, int m, double a[ ][m]);
double maximum(int n, int m, double a[n][m]) {
    double r = a[0][0];
    for (int i = 0; i < n; i++)
        for (int j = 0; j < m; j++)
            if (a[i][j] > r) r = a[i][j];
    return r;
}

int ga(int, int, int [*][*]);
int ha(int, int (*)[*]);
int ga(int n, int m, int a[n][m]) { return a[1][1] + m; }
int ha(int n, int (*p)[n]) { return p[1][0] + n; }

static int k3(int n, int (*p)[n]) { return p[1][0]; }
static int call(int (*fp)(int n, int a[n][n]), int k, int (*p)[3]) { return fp(k, p); }
static int a10(int n, int a[static 2][n]) { return a[1][n - 1]; }
static int a10c(int n, int a[const 2][n]) { return a[1][0]; }
static int a12(int n, int m, int (*a)[m]) {
    int (*q)[m] = a + n;
    return (int)(q - a) * 10 + q[-1][m - 1];
}
static int a13(int n, int a[n][n]) { int *q = &n; *q = 1; return (int)sizeof *a + a[1][1]; }

static int e01(int a[g(1, 2)][g(2, 3)], int b[g(3, 2)][g(4, 3)]) { return a[1][2] + b[1][2]; }
static int e02(int n, int a[n][n]) {
    n = 1;
    int (*p)[n] = a;
    return (int)sizeof *a * 10 + (int)sizeof *p;
}
static int e03(int a[cnt(3)]) { return a[0]; }
static int e04(int n, int a[n]) { int s = 0; for (int i = 0; i < n; i++) s += a[i]; return s; }
static int n0 = 3;
static int e06(int a[][n0]) { n0 = 9; return (int)sizeof *a + a[1][0]; }
static jmp_buf jb;
static void jump(void) { longjmp(jb, 1); }
static int e07(int n, int a[n][n]) {
    volatile int r = 0;
    if (setjmp(jb) == 0) { jump(); return 99; }
    r = a[1][1] + (int)sizeof *a;
    return r;
}
static int e08(int n, int m, int a[n][m]) { return (int)sizeof *a + 7; }
static int e09(int n, int (*p)[n]) { int k = 0; L: k++; if (k < 3) goto L; return k + (int)sizeof *p; }
static int e10(int n, int a[n][n]) { int c[n][n]; c[1][1] = a[1][1]; return c[1][1] + (int)sizeof c; }
static int e13(int a[2][cnt(3)]) {
    volatile int k = 0;
L:  if (setjmp(jb) == 0) jump();
    if (++k < 3) goto L;
    return a[1][2] * 10 + called;
}

int main(void) {
    int b35[3][5] = {{0}}; b35[1][2] = 7;
    if (a01(3, 5, b35) != 35) return 1;
    int b44[4][4] = {{0}}; b44[2][2] = 9;
    if (a02(4, b44) != 25) return 2;
    int b234[2][3][4] = {{{0}}}; b234[1][2][3] = 11;
    if (a03(2, 3, 4, b234) != 23) return 3;
    static double d4[4][308];
    addscalar(4, 2, d4, 2.0);
    if ((int)(d4[3][307] + d4[0][0]) != 4) return 4;
    double d23[2][3] = {{1, 2, 3}, {4, 42, 6}};
    if (maximum(2, 3, d23) != 42) return 5;
    int b[2][3] = {{0, 1, 2}, {3, 4, 5}};
    if (ga(2, 3, b) * 10 + ha(3, b) != 76) return 6;
    int (*fp)(int n, int (*)[n]) = k3;
    if (fp(3, b) != 3) return 7;
    int b33[3][3] = {{0}}; b33[1][0] = 13;
    if (call(k3, 3, b33) != 13) return 8;
    if (a10(3, b) * 10 + a10c(3, b) != 53) return 9;
    int b34[3][4] = {{0}}; b34[2][3] = 7;
    if (a12(3, 4, b34) != 37) return 10;
    int b44b[4][4] = {{0}}; b44b[1][1] = 5;
    if (a13(4, b44b) != 21) return 11;
    int x23[2][3] = {{0}};
    lg = 0;
    e01(x23, x23);
    if (lg != 194) return 12;   /* 1, 2, 3, 4: outer first, in parameter order */
    int b44c[4][4];
    if (e02(4, b44c) != 164) return 13;
    int x3[3] = {5};
    called = 0;
    if (e03(x3) * 10 + called != 50) return 14;   /* not variably modified: not evaluated */
    int x1[1] = {9};
    if (e04(0, x1) != 0) return 15;
    int x2[2][3] = {{0}, {4}};
    if (e06(x2) != 16) return 16;
    int b33b[3][3] = {{0}}; b33b[1][1] = 6;
    if (e07(3, b33b) != 18) return 17;
    int x11[1][1];
    if (e08(0, 1, x11) != 11) return 18;   /* outermost 0: evaluated, no trap */
    int b22[2][2];
    if (e09(2, b22) != 11) return 19;
    int b22b[2][2] = {{0}}; b22b[1][1] = 3;
    if (e10(2, b22b) != 19) return 20;
    int b23[2][3] = {{0}}; b23[1][2] = 4;
    called = 0;
    if (e13(b23) != 41) return 21;
    return 0;
}
