/* #173 (Owner 2026-10-26) — at file scope, a parameter named like an
 * enumeration constant hides it for the rest of the parameter list (6.2.1p4),
 * so in `int a[2][N]` the bound is the parameter: a variable inner bound,
 * which wvmcc rejected (D2) until #296, in the prototype and in the
 * definition. Before #173 the bound was folded to the enum's 3 and f(5, g)
 * returned 17; C17 gives 25. */
enum { N = 3 };
int f(int N, int a[2][N]);
int f(int N, int a[2][N]) { return (int)sizeof a[0] + N; }
int main(void) { int g[2][5] = {{0}}; return f(5, g) == 25 ? 0 : 1; }
