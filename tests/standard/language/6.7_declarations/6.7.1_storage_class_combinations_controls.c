/* LANG-6.7.1-02 (#222) — controls for 6.7.1p2: _Thread_local with static or
 * extern, in either order, and a single storage-class specifier in each
 * position stay accepted. Compiled with -c; passes when no error is
 * reported. */
static _Thread_local int a;
_Thread_local static int b;
extern _Thread_local int c;
_Thread_local extern int d;
typedef int T;
static T s;
extern int e;
int f(register int p) { auto int q = p; static int r; return q + r + s + e; }
