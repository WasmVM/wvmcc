/* #173 (R5, prototype form) — rejected until #296. In a prototype an inner
 * variable bound is treated as `[*]` (6.7.6.2p5), and the prototype is
 * compatible with the definition below, whose bounds are constant
 * (6.7.6.3p15, 6.7.6.2p6). */
int at(int n, int m, int a[n][m]);
int at(int n, int m, int a[2][3]) { return a[1][1] + n + m; }
int main(void) { int g[2][3] = {{0}}; return at(2, 3, g) == 5 ? 0 : 1; }
