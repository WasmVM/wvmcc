/* LANG-6.5.1-04 (#221) — an identifier is in scope only after its
 * declarator (6.2.1p7), so a use before its declaration is a use of an
 * undeclared identifier (6.5.1p2 and its footnote 92), even though the name
 * is declared further down. One test per ROW (-DROW=n); each passes only on
 * the diagnostic at the use, where host cc reports it. */
#if ROW == 1
static int *q = &v;
int v = 5;
#elif ROW == 2
int *q = &v;
int v;
#elif ROW == 3
int *q = a;
int a[2];
#elif ROW == 4
int n = sizeof v;
int v;
#elif ROW == 5
int e = E1;
enum { E1 = 3 };
#elif ROW == 6
int f(void) { return w; }
int w = 7;
#elif ROW == 7
int *g(void) { return &w; }
int w;
#elif ROW == 8
int f(void) { return h(); }
int h(void) { return 0; }
#else
#error "select a row with -DROW=1..8"
#endif
