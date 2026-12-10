/* 6.7.9_static_union_unknown_member.c — LANG-6.7.9-11 (#196). Verify=compile-fail.
 * A designator must name a member (6.7.9p7). Since #196 the union check
 * leaves an unknown member to the designator check, which since #209 is
 * checkDesignatorIndexRanges; this guards that the error is still reported. */
struct In { int x, y; };
union U { int a; struct In in; };
static union U u = { .zz = 1 };
int main(void) { return u.a; }
