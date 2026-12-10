/* 6.7.2.1_anonymous_member_init_internal_name.c — LANG-6.7.2.1-09 (#197).
 * One test per ROW (-DROW=n). Each file-scope initializer is rewritten into
 * its fully braced form, in which the anonymous member is selected by an
 * internal designator ("#anon:<position>") at the top level, where the
 * member-designator check reads it. Rows 1 and 2 are valid and must compile;
 * row 3 must report its excess value. Every row fails if any output shows the
 * internal name. */
struct E { int a; struct { int p, q; }; int z; };
union V { struct { int p, q; }; long l; };
#if ROW == 1
static struct E v = { .q = 7, 8 };
#elif ROW == 2
static union V v = { .q = 1 };
#elif ROW == 3
static struct E v = { .q = 7, 8, 9, 10 };   /* 9 and 10: no member left */
#else
#error "select a row with -DROW=1..3"
#endif
int main(void) { return (int)sizeof v - (int)sizeof v; }
