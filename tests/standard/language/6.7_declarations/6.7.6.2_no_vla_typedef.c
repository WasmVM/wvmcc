/* #173 (R8), #295 — a block-scope typedef of a VLA type. Before #173 it
 * compiled with a warning and sizeof(T) was 0 instead of 16; #173 rejected it
 * (D1); since #295 it runs with the typedef's run-time size. */
static int f(int n) { typedef int T[n]; T t; return (int)sizeof t; }
int main(void) { return f(4) == 16 ? 0 : 1; }
