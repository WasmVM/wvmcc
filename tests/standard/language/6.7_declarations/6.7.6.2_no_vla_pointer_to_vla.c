/* #173 (R6), #295 — a pointer to a VLA. Before #173 it compiled with a
 * warning and sizeof *p was 4 instead of 12; #173 rejected it (D1); since
 * #295 it runs with the run-time stride: p[1][1] is g[1][1], 4, and the sum
 * is 16 (host cc too). The expected 17 here before #295, when the row only
 * had to fail to compile, was wrong. */
static int f(int n, int (*g)[3]) { int (*p)[n] = g; return p[1][1] + (int)sizeof *p; }
int main(void) { int g[2][3] = {{0, 1, 2}, {3, 4, 5}}; return f(3, g) == 16 ? 0 : 1; }
