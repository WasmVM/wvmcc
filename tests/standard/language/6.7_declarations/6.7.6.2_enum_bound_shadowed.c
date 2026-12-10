/* #173, #293 — name lookup follows scope: the local `N` hides the enumeration
 * constant, so `a[N]` is a variable length array and sizeof a == 20. */
enum { N = 3 };
static int f(void) { int N = 5; int a[N]; return (int)sizeof a; }
int main(void) { return f() == 20 ? 0 : 1; }
