/* 6.6_strict_constant_expression_controls.c — LANG-6.6-04, LANG-6.6-07 (#280).
 * Verify=exit 0. Controls for 6.6_strict_constant_expressions.c: the
 * conforming spellings stay accepted, with their values.
 * - A floating constant as the immediate operand of a cast to an integer type
 *   is an integer constant expression (6.6p6), also in parentheses (6.5.1p5),
 *   in each context of rows 1-6.
 * - A comparison of floating operands is an arithmetic constant expression
 *   (6.6p8), so it may initialize a static-storage object (6.7.9p4), also
 *   cast to an integer type.
 * - sizeof of a string literal is an integer constant expression; `&"ab"[1]`
 *   is an address constant (6.6p9).
 * - An address constant cast to a pointer type is still one (6.6p9), and an
 *   arithmetic constant cast to an integer type is still arithmetic (6.6p8).
 * Each check returns its own code. */
int obj;

_Static_assert((int)1.0 == 1, "(int)1.0");
_Static_assert((int)(2.5) == 2, "(int)(2.5)");
int a[(int)3.0];
enum { E = (int)4.0 };
struct S { int b : (int)5.0; };
_Static_assert(sizeof "abc" == 4, "sizeof a string literal");
int sa[sizeof "ab"];

static int s1 = 1.0 < 2.0;
static int s2 = 2.0 < 1.0;
static long s3 = (long)(1.0 < 2.0);
static const char *s4 = &"ab"[1];
static char *s5 = (char *)&obj;
static long s6 = (long)1.5;
static int *s7 = (int *)(char *)&obj;

static int f(int x) {
    int b[(int)2.0];
    switch (x) {
    case (int)6.0: return (int)sizeof b;
    }
    return 0;
}

int main(void) {
    static int s8 = 1.0 < 2.0;
    static char *s9 = (char *)&obj;
    if (sizeof a != 3 * sizeof(int)) return 1;
    if (E != 4) return 2;
    struct S t = { 0 };
    t.b = -1;
    if (t.b != -1) return 3;   /* a 5-bit signed field holds -1 */
    if (sizeof sa != 3 * sizeof(int)) return 4;
    if (s1 != 1 || s2 != 0) return 5;
    if (s3 != 1) return 6;
    if (*s4 != 'b') return 7;
    if (s5 != (char *)&obj) return 8;
    if (s6 != 1) return 9;
    if (s7 != &obj) return 10;
    if (f(6) != 2 * (int)sizeof(int)) return 11;
    if (s8 != 1) return 12;
    if (s9 != (char *)&obj) return 13;
    return 0;
}
