/* #173 (R7), #293 — `sizeof` of a VLA type name at block scope is its
 * run-time size, 20 here (6.5.3.4p2). */
static int f(int n) { return (int)sizeof(int[n]); }
int main(void) { return f(5) == 20 ? 0 : 1; }
