/* 6.6_file_scope_sizeof_expr.c — LANG-6.6-09 (#255). Verify=run, exit 0.
 * At file scope, `sizeof expr` (operand not a VLA) is an integer constant
 * expression (6.6p6), so it may be an array bound, which is then not a VLA
 * (6.7.6.2p4), and an enumerator's value (6.7.2.2p2). It used to be rejected
 * as a variably-modified type or a non-constant enumerator value, and a struct
 * member's bound came out as 1. One check per row; the values are host cc's.
 *   T1 array bound                 T5 later enumerators follow (6.7.2.2p3)
 *   T2 enumerator value            T6 such an enumerator as an array bound
 *   T3 struct member's bound       T7 parenthesized operand `sizeof(x)`
 *   T4 typedef's bound
 * Controls (`sizeof(type)`): 6.6_file_scope_sizeof_controls.c; a real VLA at
 * file scope stays an error: 6.6_file_scope_vla.c. */
int x;
char buf[sizeof x * 12];                        /* T1 */
enum { E = sizeof x * 3 };                      /* T2 */
struct S { char m[sizeof x * 2]; }; struct S s; /* T3 */
typedef char T[sizeof x + 1]; T t;              /* T4 */
enum { A = sizeof x, B, C = B * 2 };            /* T5 */
enum { N = sizeof x * 2 }; char arr[N];         /* T6 */
char b[sizeof(x) * 2]; enum { P = sizeof(x) * 3 }; /* T7 */

int main(void)
{
    if (sizeof buf != 48) return 1;
    if (E != 12) return 2;
    if (sizeof s.m != 8 || sizeof(struct S) != 8) return 3;
    if (sizeof(T) != 5 || sizeof t != 5) return 4;
    if (A != 4 || B != 5 || C != 10) return 5;
    if (N != 8 || sizeof arr != 8) return 6;
    if (sizeof b != 8 || P != 12) return 7;
    return 0;
}
