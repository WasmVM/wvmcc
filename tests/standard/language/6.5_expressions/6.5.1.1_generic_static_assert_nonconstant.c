/* LANG-6.7.10-02 — in a _Static_assert, a generic selection whose selected
 * association is not an integer constant expression is rejected (6.7.10p3,
 * 6.6p6), whether the controlling expression has pointer or int type (#277). */
static char *gp;
static struct s { int m; } *ps;
#if ROW == 1
_Static_assert(_Generic(gp, char *: ps->m, default: 1), "selected: not constant");
#elif ROW == 2
_Static_assert(_Generic(0, int: ps->m, default: 1), "selected: not constant");
#endif
int main(void) { return 0; }
