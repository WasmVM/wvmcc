/* LANG-6.7.8-05, LANG-6.7.6.2-03 (#295) — typedefs of a variably modified
 * type at block scope. The size expressions are evaluated each time the
 * typedef declaration is reached, in the order of execution (6.8p3), also when
 * no object is declared with it (6.7.8p3), and a use of the typedef-name does
 * not evaluate them again: an object, a `sizeof` and a pointer declared with
 * it all have the size the typedef had when it was reached. Exit code: the
 * number of the first failed row. */

static int k;
static int g(void) { return ++k + 1; }
static int b[12];

static int p07(int n) {    /* the typedef's n, not the n at the use */
    typedef int T[n];
    n += 3;
    T x;
    x[1] = 5;
    return (int)sizeof x + (int)sizeof(T) + x[1];
}
static int q06(void) {     /* evaluated once, at the typedef */
    k = 0;
    typedef int T[g()];
    T x, y;
    return k * 100 + (int)sizeof x + (int)sizeof y;
}
static int q07(void) {     /* evaluated with no object */
    k = 0;
    typedef int T[g()];
    return k;
}
static int p08(int n) {    /* a pointer to it */
    typedef int T[n];
    T *p = (void *)b;
    return p[2][1] + (int)sizeof *p;
}
static int loop(void) {    /* each time the typedef is reached */
    int s = 0;
    for (int i = 0; i < 3; i++) {
        typedef char T[i + 1];
        s += (int)sizeof(T);
    }
    return s;
}
static int arr(int n) {    /* an array of a VLA typedef is a VLA */
    typedef int T[n];
    T a[n];
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) a[i][j] = i * 10 + j;
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) if (a[i][j] != i * 10 + j) return -1;
    return a[1][2] + (int)sizeof a;
}
static int ptrdef(int n) { /* a typedef of a pointer to a VLA, and a static one */
    typedef int (*P)[n];
    static P q;
    q = (void *)b;
    P r = q + 1;
    return (int)sizeof *q + (*r)[1];
}

int main(void) {
    for (int i = 0; i < 12; i++) b[i] = i;
    if (p07(2) != 21) return 1;
    if (q06() != 116) return 2;
    if (q07() != 1) return 3;
    if (p08(4) != 25) return 4;
    if (loop() != 6) return 5;
    if (arr(4) != 76) return 6;
    if (ptrdef(4) != 21) return 7;
    return 0;
}
