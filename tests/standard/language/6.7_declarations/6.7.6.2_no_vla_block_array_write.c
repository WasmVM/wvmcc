/* #173 (R2), #294 — writing to and reading from a block-scope VLA. */
static int f(int n) { int a[n]; a[n - 1] = 1; return a[n - 1]; }
int main(void) { return f(3) == 1 ? 0 : 1; }
