/* #173 (R4) — a parameter's outermost array bound may stay non-constant or
 * [*]: adjustment to a pointer (C17 6.7.6.3p7) removes it, so the parameter's
 * type is not variably modified (D2, Owner 2026-10-26). These must keep
 * compiling and give the C17 values, in a prototype and in a definition. */
static int last(int n, int a[n]) { return a[n - 1]; }
static int first_plus(int n, int a[*]);
static int first_plus(int n, int a[n]) { return a[0] + n; }
static int row1col2(int n, int a[n][4]) { return a[1][2]; }
int main(void) {
    int v[3] = {4, 5, 6};
    int g[2][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}};
    if (last(3, v) != 6) return 1;
    if (first_plus(3, v) != 7) return 2;
    if (row1col2(2, g) != 6) return 3;
    return 0;
}
