/* 6.7.9_member_braced_string.c — LANG-6.7.9-09 (#288). Verify=exit.
 * 6.7.9p14, p15: an array of character type may be initialized by a string
 * literal, optionally enclosed in braces; successive characters initialize
 * the elements, the terminating null too if there is room. This holds for a
 * character array that is a member or an element of the object initialized,
 * not only for the object itself. Such a subobject got the low byte of the
 * literal's address in its element 0 instead: with braces in a static object,
 * with or without braces in an automatic one. Each row returns its own code;
 * host cc returns 0. */
#include <stddef.h>

struct C { char s[4]; int z; };
struct U { unsigned char s[4]; int z; };
struct G { signed char s[4]; int z; };
struct L { char s[6]; int z; };
struct E { char s[3]; int z; };
struct O { int a; struct C c; };
struct M { char s[2][4]; int z; };
struct W { wchar_t s[4]; int z; };

/* The n bytes at p are those at q. */
static int same(const void *p, const void *q, int n) {
    const unsigned char *a = p, *b = q;
    for (int i = 0; i < n; ++i)
        if (a[i] != b[i]) return 0;
    return 1;
}

static int wabc(const struct C *c) { return same(c->s, "abc", 4) && c->z == 7; }
static int wab2(const char m[2][4]) { return same(m[0], "ab\0\0", 4) && same(m[1], "cd\0\0", 4); }
static int wide(const struct W *w) {
    return w->s[0] == L'a' && w->s[1] == L'b' && w->s[2] == 0 && w->s[3] == 0 && w->z == 7;
}

/* Static storage, file scope. */
struct C f1 = { .s = { "abc" }, 7 };                           /* R1 issue row 1 */
struct C f2 = { { "abc" }, 7 };                                /* R2 issue row 2 */
struct U f7 = { { "abc" }, 7 };                                /* R7 unsigned char */
struct G f9 = { { "abc" }, 7 };                                /* R8 signed char */
struct L f11 = { { "ab" }, 7 };                                /* R9 shorter than the array */
struct E f13 = { { "abc" }, 7 };                               /* R10 no room for the null */
struct O f15 = { 1, { { "abc" }, 7 } };                        /* R11 nested member */
struct O f17 = { .c.s = { "abc" }, .c.z = 7 };                 /* R12 nested designator */
struct C f19[2] = { { { "ab" }, 7 }, { { "cd" }, 8 } };        /* R13 array of structs */
char f23[2][4] = { { "ab" }, { "cd" } };                       /* P3 elements */
struct C *f27 = &(struct C){ { "abc" }, 7 };                   /* P6 compound literal */
struct W f30 = { { L"ab" }, 7 };                               /* P8 wide string */

int main(void) {
    if (!wabc(&f1)) return 1;
    if (!wabc(&f2)) return 2;
    {   static struct C b = { .s = { "abc" }, 7 }; if (!wabc(&b)) return 3; }        /* R3 block static */
    {   static struct C b = { { "abc" }, 7 }; if (!wabc(&b)) return 4; }             /* R4 block static */
    {   struct C a = { .s = { "abc" }, 7 }; if (!wabc(&a)) return 5; }               /* R5 issue row 3 */
    {   struct C a = { { "abc" }, 7 }; if (!wabc(&a)) return 6; }                    /* R6 automatic */
    if (!same(f7.s, "abc", 4) || f7.z != 7) return 7;
    {   struct U a = { { "abc" }, 7 }; if (!same(a.s, "abc", 4) || a.z != 7) return 8; }
    if (!same(f9.s, "abc", 4) || f9.z != 7) return 9;
    {   struct G a = { { "abc" }, 7 }; if (!same(a.s, "abc", 4) || a.z != 7) return 10; }
    if (!same(f11.s, "ab\0\0\0", 6) || f11.z != 7) return 11;
    {   struct L a = { { "ab" }, 7 }; if (!same(a.s, "ab\0\0\0", 6) || a.z != 7) return 12; }
    if (!same(f13.s, "abc", 3) || f13.z != 7) return 13;
    {   struct E a = { { "abc" }, 7 }; if (!same(a.s, "abc", 3) || a.z != 7) return 14; }
    if (f15.a != 1 || !wabc(&f15.c)) return 15;
    {   struct O a = { 1, { { "abc" }, 7 } }; if (a.a != 1 || !wabc(&a.c)) return 16; }
    if (f17.a != 0 || !wabc(&f17.c)) return 17;
    {   struct O a = { .c.s = { "abc" }, .c.z = 7 }; if (a.a != 0 || !wabc(&a.c)) return 18; }
    if (!same(f19[0].s, "ab\0", 4) || f19[0].z != 7 || !same(f19[1].s, "cd\0", 4) || f19[1].z != 8) return 19;
    {   struct C a[2] = { { { "ab" }, 7 }, { { "cd" }, 8 } };
        if (!same(a[0].s, "ab\0", 4) || a[0].z != 7 || !same(a[1].s, "cd\0", 4) || a[1].z != 8) return 20; }
    {   struct C a = { .s = "abc", 7 }; if (!wabc(&a)) return 21; }                   /* P1 automatic, no braces */
    {   struct C a = { "abc", 7 }; if (!wabc(&a)) return 22; }                        /* P2 automatic, no braces */
    if (!wab2(f23)) return 23;
    {   char a[2][4] = { { "ab" }, { "cd" } }; if (!wab2(a)) return 24; }            /* P3 automatic */
    {   char a[2][4] = { "ab", "cd" }; if (!wab2(a)) return 25; }                    /* P4 automatic, no braces */
    {   struct M a = { { "ab", "cd" }, 7 }; if (!wab2(a.s) || a.z != 7) return 26; } /* P5 automatic */
    if (!wabc(f27)) return 27;
    {   struct C *p = &(struct C){ { "abc" }, 7 }; if (!wabc(p)) return 28; }        /* P6 block */
    {   struct C a = (struct C){ .s = "abc", 7 }; if (!wabc(&a)) return 29; }        /* P7 block, no braces */
    if (!wide(&f30)) return 30;
    {   struct W a = { { L"ab" }, 7 }; if (!wide(&a)) return 31; }                   /* P8 automatic */
    return 0;
}
