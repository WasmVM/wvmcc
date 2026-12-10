/* 6.6_strict_constant_expressions.c — LANG-6.6-04, LANG-6.6-07 (#280).
 * Verify=compile-fail, one test per ROW (-DROW=n); each row is one error.
 * wvmcc accepts no forms of constant expressions beyond 6.6p6-p9:
 * - Rows 1-7: a comparison of floating operands is not an integer constant
 *   expression (6.6p6: a floating constant is an operand only as the
 *   immediate operand of a cast to an integer type), in a _Static_assert
 *   (6.7.10p3), a file-scope array size (6.7.6.2p2, p4), an enumerator value
 *   (6.7.2.2p2), a bit-field width (6.7.2.1p4), a case label (6.8.4.2p3) and
 *   the size of a block-scope `static` array (a VLA then, 6.7.6.2p4, which
 *   cannot have static storage duration: 6.7.6.2p2); row 7 casts the whole.
 * - Rows 8-12: a subscripted string literal is neither an integer (6.6p6)
 *   nor an arithmetic (6.6p8) constant expression: _Static_assert, file-scope
 *   array size, enumerator, case label, and a static initializer (6.7.9p4).
 * - Rows 13-16: an address constant cast to an integer type is neither an
 *   arithmetic constant expression (6.6p8: casts from arithmetic types only)
 *   nor an address constant (6.6p9: pointer type), so it cannot initialize
 *   an object with static storage duration (6.7.9p4).
 * Controls: 6.6_strict_constant_expression_controls.c. */
int obj;
#if ROW == 1
_Static_assert(1.0 < 2.0, "float comparison");
#elif ROW == 2
int a[1.5 > 1.0 ? 3 : 1];
#elif ROW == 3
enum { E = 1.0 < 2.0 };
#elif ROW == 4
struct S { int b : (1.0 < 2.0) + 1; };
#elif ROW == 5
int f(int x) { switch (x) { case (2.0 == 2.0) - 1: return 1; } return 0; }
#elif ROW == 6
int f(void) { static int a[1.5 > 1.0 ? 3 : 1]; return (int)sizeof a; }
#elif ROW == 7
_Static_assert((int)(1.0 < 2.0), "cast of a float comparison");
#elif ROW == 8
_Static_assert("ab"[1] == 'b', "string subscript");
#elif ROW == 9
int a["abc"[0]];
#elif ROW == 10
enum { E = "ab"[0] };
#elif ROW == 11
int f(int x) { switch (x) { case "ab"[0]: return 1; } return 0; }
#elif ROW == 12
static char c = "ab"[1];
#elif ROW == 13
static long v = (long)&obj;
#elif ROW == 14
static int v = (int)&obj;
#elif ROW == 15
static char v = (char)&obj;
#elif ROW == 16
static long v = (long)&obj + 1;
#else
#error "select a row with -DROW=1..16"
#endif
