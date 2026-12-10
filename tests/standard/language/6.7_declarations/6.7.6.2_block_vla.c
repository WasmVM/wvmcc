/* LANG-6.7.6.2-03 (#293, #294) — 6.7.6.2p4: an array whose size is not an
 * integer constant expression is a variable length array. A block-scope VLA
 * is read and written through its name, through a pointer to its first
 * element and in a called function; its element type may be a scalar, a
 * pointer, a structure or a fixed-size array (`int a[n][4]`, an array
 * typedef), and it may be declared in the first clause of a `for` (6.8.5p5).
 * Exit code: the number of the first failed check. */

struct S { int x; double y; };
typedef int R[4];

static void fill(int *p, int n) {
    for (int i = 0; i < n; ++i) p[i] = 100 + i;
}

static int run(int n) {
    char c[n];
    int a[n];
    double d[n];
    struct S s[n];
    int *ptr[n];
    for (int i = 0; i < n; ++i) {
        c[i] = (char)(i + 1);
        a[i] = i * 3 + 1;
        d[i] = i + 0.5;
        s[i].x = i;
        s[i].y = i * 2.0;
        ptr[i] = &a[i];
    }
    for (int i = 0; i < n; ++i) {
        if (c[i] != (char)(i + 1)) return 1;
        if (a[i] != i * 3 + 1) return 2;
        if (d[i] != i + 0.5) return 3;
        if (s[i].x != i || s[i].y != i * 2.0) return 4;
        if (*ptr[i] != i * 3 + 1) return 5;
    }
    int *p = a;
    for (int i = 0; i < n; ++i) p[i] += 1;
    for (int i = 0; i < n; ++i) if (*(a + i) != i * 3 + 2) return 6;
    fill(a, n);
    for (int i = 0; i < n; ++i) if (a[i] != 100 + i) return 7;

    int m[n][4];
    R r[n];
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < 4; ++j) { m[i][j] = i * 10 + j; r[i][j] = i - j; }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < 4; ++j)
            if (m[i][j] != i * 10 + j || r[i][j] != i - j) return 8;

    int sum = 0;
    for (int k = 0, f[n]; k < n; ++k) { f[k] = k; sum += f[k]; }
    if (sum != n * (n - 1) / 2) return 9;
    return 0;
}

int main(void) { return run(7); }
