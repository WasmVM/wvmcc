/* 6.7.9_member_braced_string_controls.c — LANG-6.7.9-09 (#288). Verify=exit.
 * Controls for 6.7.9_member_braced_string.c: initializers that were already
 * right and are next to the change. A string literal for a character array
 * member of a static object without braces, and for a whole character array
 * with braces (6.7.9p14); string elements of a static two-dimensional
 * character array; a string literal for a pointer, braced (6.7.9p11) or as an
 * element, which stays the literal's address; a character array initialized
 * by a braced list of characters, positional or designated. Each row returns
 * its own code; host cc returns 0. */
struct C { char s[4]; int z; };
struct M { char s[2][4]; int z; };
struct P { const char *p; int z; };
struct A { const char *p[2]; int z; };

static int same(const void *p, const void *q, int n) {
    const unsigned char *a = p, *b = q;
    for (int i = 0; i < n; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int wabc(const struct C *c) { return same(c->s, "abc", 4) && c->z == 7; }
static int wab2(const char m[2][4]) { return same(m[0], "ab\0\0", 4) && same(m[1], "cd\0\0", 4); }

struct C g1 = { .s = "abc", 7 };                      /* K1 no braces, designated */
struct C g2 = { "abc", 7 };                           /* K2 no braces, positional */
static char g3[4] = { "abc" };                        /* K3 the whole array, braced */
struct M g5 = { { "ab", "cd" }, 7 };                  /* K4 elements of a member */
char g6[2][4] = { "ab", "cd" };                       /* K4 elements */
struct P g7 = { { "abc" }, 7 };                       /* K5 braced pointer */
struct A g9 = { { "ab", "cd" }, 7 };                  /* K6 array of pointers */
struct C g11 = { { 'a', 'b' }, 7 };                   /* K7 braced characters */
struct C g13 = { .s = { [1] = 'x' }, 7 };             /* K8 designator in the array */

int main(void) {
    if (!wabc(&g1)) return 1;
    if (!wabc(&g2)) return 2;
    if (!same(g3, "abc", 4)) return 3;
    {   char a[4] = { "abc" }; if (!same(a, "abc", 4)) return 4; }
    if (!wab2(g5.s) || g5.z != 7) return 5;
    if (!wab2(g6)) return 6;
    if (!same(g7.p, "abc", 4) || g7.z != 7) return 7;
    {   struct P a = { { "abc" }, 7 }; if (!same(a.p, "abc", 4) || a.z != 7) return 8; }
    if (!same(g9.p[0], "ab", 3) || !same(g9.p[1], "cd", 3) || g9.z != 7) return 9;
    {   struct A a = { { "ab", "cd" }, 7 };
        if (!same(a.p[0], "ab", 3) || !same(a.p[1], "cd", 3) || a.z != 7) return 10; }
    if (!same(g11.s, "ab\0", 4) || g11.z != 7) return 11;
    {   struct C a = { { 'a', 'b' }, 7 }; if (!same(a.s, "ab\0", 4) || a.z != 7) return 12; }
    if (!same(g13.s, "\0x\0", 4) || g13.z != 7) return 13;
    {   struct C a = { .s = { [1] = 'x' }, 7 }; if (!same(a.s, "\0x\0", 4) || a.z != 7) return 14; }
    return 0;
}
