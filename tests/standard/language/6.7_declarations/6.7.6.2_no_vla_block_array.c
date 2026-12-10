/* #173 (R1), #293 — `sizeof` of a block-scope variable length array is its
 * run-time size, 12 here (6.5.3.4p2). */
static int f(int n) { int a[n]; return (int)sizeof a; }
int main(void) { return f(3) == 12 ? 0 : 1; }
