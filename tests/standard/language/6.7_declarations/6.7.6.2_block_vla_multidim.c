/* LANG-6.7.6.2-03, LANG-6.5.3.4-04 (#295) — multi-dimensional variable length
 * arrays at block scope. An array whose bound is not an integer constant
 * expression, or whose element type is such an array, is a VLA type
 * (6.7.6.2p4); every bound is evaluated where the declaration is reached
 * (6.8p3), outermost first, and the element strides, `sizeof` and pointer
 * arithmetic use the run-time sizes. `sizeof` evaluates an operand of VLA
 * type (6.5.3.4p2). Exit code: the number of the first failed row. */

static int seq;
static int g(int d) { seq = seq * 10 + d; return 2; }

static int p01(int n, int m) {   /* a[i][j]: every element keeps its own value */
    int a[n][m];
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) a[i][j] = i * 10 + j;
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) if (a[i][j] != i * 10 + j) return -1;
    return a[2][1];
}
static int p02(int n) {          /* constant inner bound (E2) */
    int a[n][4];
    for (int i = 0; i < n; i++) for (int j = 0; j < 4; j++) a[i][j] = i * 10 + j;
    return a[2][1] + (int)sizeof a[0];
}
static int p03(int m) {          /* constant outer bound, run-time inner */
    int a[3][m];
    for (int i = 0; i < 3; i++) for (int j = 0; j < m; j++) a[i][j] = i * 10 + j;
    for (int i = 0; i < 3; i++) for (int j = 0; j < m; j++) if (a[i][j] != i * 10 + j) return -1;
    return a[2][1] + (int)sizeof a;
}
static int p04(int n, int m) {
    int a[n][m];
    return (int)sizeof a + (int)sizeof a[0];
}
static int q09(int n, int m, int k) {
    int a[n][m][k];
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) for (int l = 0; l < k; l++)
        a[i][j][l] = i * 100 + j * 10 + l;
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) for (int l = 0; l < k; l++)
        if (a[i][j][l] != i * 100 + j * 10 + l) return -1;
    return a[1][2][3] - 100 + (int)(sizeof a[1] / sizeof a[1][0]);
}
static int s10(void) {           /* outer bound first */
    seq = 0;
    int a[g(1)][g(2)];
    a[0][0] = 0;
    return seq + a[0][0];
}
static int s01(int n, int m) {   /* sizeof evaluates a VLA operand */
    int a[n][m];
    int i = 0;
    int s = (int)sizeof a[i++];
    return s + i * 100;
}
static int ptr(int n, int m) {   /* a + i, *(a + i), (a + i) - a */
    int a[n][m];
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) a[i][j] = i * 10 + j;
    return (*(a + 2))[1] + (a + 1)[1][3] + (int)((a + 2) - a) * 100;
}
static int p13(int n, int m) {   /* type names */
    return (int)sizeof(int[n][m]) + (int)_Alignof(int[n][m]) + (int)sizeof(char[2][m]);
}
static int s06(int n) {
    char pad = 0;
    _Alignas(int[n]) char c = 1;
    return c + pad + (int)((unsigned long)&c % _Alignof(int));
}
static int q01(int n) {          /* sizeof *&a */
    int a[n];
    return (int)sizeof *&a;
}
static int p10(int n) {          /* &a + 1 */
    int a[n];
    return (int)((char *)(&a + 1) - (char *)&a);
}
static int p10b(int n) {         /* (&a)[0][i] */
    int a[n];
    for (int i = 0; i < n; i++) a[i] = i + 40;
    return (&a)[0][2];
}

int main(void) {
    if (p01(3, 5) != 21) return 1;
    if (p02(3) != 37) return 2;
    if (p03(5) != 81) return 3;
    if (p04(3, 5) != 80) return 4;
    if (q09(2, 3, 4) != 26) return 5;
    if (s10() != 12) return 6;
    if (s01(3, 5) != 120) return 7;
    if (ptr(3, 5) != 21 + 23 + 200) return 8;
    if (p13(3, 5) != 60 + 4 + 10) return 9;
    if (s06(4) != 1) return 10;
    if (q01(3) != 12) return 11;
    if (p10(3) != 12) return 12;
    if (p10b(4) != 42) return 13;
    return 0;
}
