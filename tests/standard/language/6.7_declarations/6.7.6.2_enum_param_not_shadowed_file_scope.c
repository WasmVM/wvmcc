/* #173 — guard: at file scope an enumeration constant is still a constant
 * array bound outside parameter lists, in a parameter list where no parameter
 * hides it, and again after a parameter list ends. Expected values are C17's
 * (host cc gives the same). */
enum { N = 3 };
int g[N];
int f(int M, int a[2][N]);
int f(int M, int a[2][N]) { return (int)sizeof a[0] + M; }
int k(int N);
int h[N];
int main(void) {
    int z[2][3] = {{0}};
    if (sizeof g != 12) return 1;
    if (sizeof h != 12) return 2;
    if (f(1, z) != 13) return 3;
    return 0;
}
