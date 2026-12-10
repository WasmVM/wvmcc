/* 6.7.9_block_static_aggregate_constant_controls.c — LANG-6.7.9-04 (#264).
 * Verify=exit 0. Controls for 6.7.9_block_static_aggregate_nonconstant.c:
 * block-scope static arrays, structs and unions whose braced initializers
 * hold only constant expressions and string literals stay accepted, with
 * host cc's values: arithmetic constants (c1), a struct with designators
 * (c2), a union (c3), nested braces with brace elision (c4), string literals
 * (c5) and address constants (c6). Each check returns its own code. */
struct P { int m; } gs = { 9 };
struct Q { int a; int b; };
union U { int i; double d; };
enum { E = 3 };

int main(void) {
    static int sv = 5;
    static int sa[3] = { 6, 7, 8 };
    static int c1[3] = { E, 1 + 2, sizeof(int) };
    static struct Q c2 = { .b = 2, .a = E * 2 };
    static union U c3 = { 3 };
    static int c4[2][2] = { { 1, 2 }, 3, 4 };
    static const char *c5[2] = { "ab", &"cd"[1] };
    static char c5s[3] = { "xy" };
    static int *c6[3] = { &sv, sa + 1, [2] = &gs.m };
    if (c1[0] != 3 || c1[1] != 3 || c1[2] != (int)sizeof(int)) return 1;
    if (c2.a != 6 || c2.b != 2) return 2;
    if (c3.i != 3) return 3;
    if (c4[0][1] != 2 || c4[1][0] != 3 || c4[1][1] != 4) return 4;
    if (c5[0][1] != 'b' || *c5[1] != 'd' || c5s[1] != 'y' || c5s[2] != 0) return 5;
    if (c6[0] != &sv || *c6[1] != 7 || *c6[2] != 9) return 6;
    return 0;
}
