/* 6.7.9_declared_array_size.c — LANG-6.7.9-13 (#235). Verify=run, exit 0.
 * A declared array of unknown size is completed from its initializer
 * (6.7.9p22) with brace elision (p20) at block scope too, and a string
 * literal in braces initializes a character array as the string does (p14,
 * p15), sized or not, at every scope and in a compound literal. The size is
 * known to sema, so sizeof works in _Static_assert and in an array bound.
 * Each row returns its own code; the values are host cc's. Before #235 every
 * row failed except the controls (row 16); rows 12-15 did not compile. */
#include <stddef.h>
#include <stdint.h>   /* char16_t and char32_t are these types (7.28) */

struct S { int a, b; };
static char g1[4] = { "abc" };
static char g2[] = { "ab" "cd" };
static char *g3 = (char[]){ "xyz" };

int main(void)
{
    {   struct S a[] = { 1, 2, 3, 4 };                                      /* R1 */
        if (sizeof a != 2 * sizeof(struct S) || a[1].a != 3 || a[1].b != 4) return 1; }
    {   int b[][2] = { 1, 2, 3 };                                            /* R2 */
        if (sizeof b != 4 * sizeof(int) || b[1][0] != 3 || b[1][1] != 0) return 2; }
    {   char a[4] = { "abc" }; if (a[0] != 'a' || a[2] != 'c' || a[3] != 0) return 3; }   /* R3 */
    if (g1[0] != 'a' || g1[2] != 'c') return 4;                              /* R4 */
    {   static char a[4] = { "abc" }; if (a[2] != 'c') return 5; }           /* R5 */
    {   char a[] = { "abc" }; if (sizeof a != 4 || a[2] != 'c') return 6; }  /* R6 */
    if (sizeof g2 != 5 || g2[3] != 'd') return 7;                            /* R7 */
    {   static char a[] = { "abc" "de" }; if (sizeof a != 6 || a[4] != 'e') return 8; }  /* R8 */
    {   char *p = (char[]){ "abc" };                                         /* R9 */
        if (sizeof((char[]){ "abc" }) != 4 || p[2] != 'c') return 9; }
    if (g3[0] != 'x' || g3[2] != 'z') return 10;                             /* R10 */
    {   wchar_t w[] = { L"ab" }; uint_least16_t u[] = { u"ab" }; uint_least32_t U[3] = { U"cd" };  /* R11 */
        if (sizeof w != 3 * sizeof(wchar_t) || w[1] != L'b' || sizeof u != 6 || u[1] != u'b'
            || U[0] != U'c' || U[2] != 0) return 11; }
    {   int d[] = { 1, 2, 3 }; _Static_assert(sizeof d == 3 * sizeof(int), "d"); (void)d; }  /* R12 */
    {   char s[] = "abc"; _Static_assert(sizeof s == 4, "s"); (void)s; }    /* R13 */
    {   struct S a[] = { 1, 2, 3, 4 }; _Static_assert(sizeof a == 2 * sizeof(struct S), "a"); (void)a; }  /* R14 */
    {   int d[] = { 1, 2, 3 }; int e[sizeof d / sizeof d[0]];                /* R15 */
        if (sizeof e != 3 * sizeof(int)) return 15; }
    {   char a[] = "abc"; char b[] = { 'x', 'y' }; char *s[] = { "x" };      /* R16 controls */
        if (sizeof a != 4 || sizeof b != 2 || sizeof s != sizeof(char *) || s[0][0] != 'x') return 16; }
    return 0;
}
