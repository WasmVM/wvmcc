/* LANG-6.7.6.3-04, LANG-6.7.6.2-03 (#296) — variably modified parameter types
 * in prototypes that are not definitions. In a prototype a bound that is not
 * an integer constant expression is treated as `[*]` and never evaluated
 * (6.7.6.2p5), and `[*]` may be used (6.7.6.3p12), in a named or an abstract
 * declarator, at file scope, at block scope and in a type name. Such a
 * prototype is compatible with a definition whose bounds are constant
 * (6.7.6.3p15, 6.7.6.2p6; C17 6.7.6.3 EXAMPLE 5). Exit code: the number of the
 * first failed row. */

double maximum(int n, int m, double a[n][m]);
double maximum(int n, int m, double a[*][*]);
double maximum(int n, int m, double a[ ][*]);
double maximum(int n, int m, double a[ ][m]);
double maximum(int n, int m, double a[2][3]) {
    double r = a[0][0];
    for (int i = 0; i < n; i++)
        for (int j = 0; j < m; j++)
            if (a[i][j] > r) r = a[i][j];
    return r;
}

int g(int, int, int [*][*]);
int h(int, int (*)[*]);
int g(int n, int m, int a[2][3]) { return a[1][1] + m; }
int h(int n, int (*p)[3]) { return p[1][0] + n; }

static int b[2][3] = {{0, 1, 2}, {3, 4, 5}};
static int k3(int n, int (*p)[3]) { return p[1][0] + n; }
static int called;
static int cnt(void) { called++; return 3; }

int proto_only(int a[1][cnt()]);   /* never defined, never called */

/* A parameter of pointer-to-function type whose parameter is variably
 * modified (a08). */
static int call(int (*fp)(int n, int a[n][n]), int k, int (*p)[3]) { return fp(k, p); }

static int a07(int n) {
    int (*fp)(int n, int (*)[n]) = k3;
    int (*fq)(int, int (*)[*]) = k3;
    return fp(3, b) * 10 + fq(3, b) + (int)sizeof(int (*)(int, int [*]));
}
static int a09(int n) {
    int local(int k, int (*p)[n]);    /* block-scope prototype */
    return local(n, b);
}
static int a14(void) {               /* `[*]` in a cast's type name */
    void *v = (void *)k3;
    return ((int (*)(int, int (*)[*]))v)(3, b);
}
static int a15(void) {               /* prototype-scope bounds are not evaluated */
    called = 0;
    int s = (int)sizeof(int (*)(int, int [cnt()][cnt()]));
    int (*fp)(int, int (*)[cnt()]) = k3;
    return fp(3, b) * 100 + called * 10 + s;
}

int main(void) {
    double d[2][3] = {{1, 2, 3}, {4, 42, 6}};
    if (maximum(2, 3, d) != 42) return 1;
    if (g(2, 3, b) != 7) return 2;
    if (h(3, b) != 6) return 3;
    if (a07(3) != 66 + 8) return 4;
    if (call(k3, 3, b) != 6) return 5;
    if (a09(3) != 6) return 6;
    if (a14() != 6) return 7;
    if (a15() != 608) return 8;
    if (called != 0) return 9;
    return 0;
}

int local(int k, int (*p)[3]) { return p[1][0] + k; }
