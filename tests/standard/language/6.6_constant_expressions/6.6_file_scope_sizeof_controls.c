/* 6.6_file_scope_sizeof_controls.c — LANG-6.6-09 controls (#255). Verify=run,
 * exit 0. `sizeof(type-name)` in the places 6.6_file_scope_sizeof_expr.c uses
 * `sizeof expr`; these worked before #255 and must keep working (6.6p6). The
 * values are host cc's.
 *   K1 array bound and enumerator value
 *   K2 struct member's bound and typedef's bound */
char buf[sizeof(int) * 12]; enum { E = sizeof(int) * 3 };   /* K1 */
struct S { char m[sizeof(int) * 2]; }; struct S s;          /* K2 */
typedef char T[sizeof(int) + 1]; T t;                       /* K2 */

int main(void)
{
    if (sizeof buf != 48 || E != 12) return 1;
    if (sizeof s.m != 8 || sizeof(T) != 5 || sizeof t != 5) return 2;
    return 0;
}
