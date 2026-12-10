/* 6.7.9_block_excess_controls.c — LANG-6.7.9-11 (#216). Verify=exit.
 * Controls for 6.7.9_block_excess.c: block-scope initializers that fill
 * their object exactly, or override with designators, stay accepted and give
 * the same values as host cc. R8 and R9 are a designator naming an aggregate
 * member followed by a value without braces, which starts brace elision into
 * that member; R10 and R11 are their automatic forms. R11 checks only the
 * element it names. */
union W { int a; long b; };
struct T3 { int a, b, c; };
struct N { union W w; int z; };
struct In { int x, y; };
struct M { struct In in; int z; };

int main(void) {
    union W v1 = { .a = 1, .b = 5 };                /* R1 designated override */
    union W v2 = { .b = 5, .a = 1 };                /* R2 the other way round */
    struct N n = { { .a = 1 }, 3 };                 /* R3 nested braces */
    int a[3] = { 1, 2, 3 };                         /* R4 an array filled exactly */
    char s[3] = "ab";                               /* R5 a string literal */
    struct T3 t = { .b = 2, 3 };                    /* R6 values after a designator */
    struct In p[2] = { 1, 2, 3, 4 };                /* R7 brace elision */
    static struct M m = { .in = 1, 2, 3 };          /* R8 elision after .in */
    static struct M q[2] = { [0].in = 1, 2, 3 };    /* R9 elision after [0].in */
    struct M ma = { .in = 1, 2, 3 };                /* R10 R8, automatic */
    struct M qa[2] = { [0].in = 1, 2, 3 };          /* R11 R9, automatic */
    if (v1.b != 5) return 1;
    if (v2.a != 1) return 2;
    if (n.w.a != 1 || n.z != 3) return 3;
    if (a[0] + a[1] + a[2] != 6) return 4;
    if (s[0] != 'a' || s[1] != 'b' || s[2] != 0) return 5;
    if (t.a != 0 || t.b != 2 || t.c != 3) return 6;
    if (p[1].x != 3 || p[1].y != 4) return 7;
    if (m.in.x != 1 || m.in.y != 2 || m.z != 3) return 8;
    if (q[0].in.x != 1 || q[0].in.y != 2 || q[0].z != 3 || q[1].in.x != 0) return 9;
    if (ma.in.x != 1 || ma.in.y != 2 || ma.z != 3) return 10;
    if (qa[0].in.x != 1 || qa[0].in.y != 2 || qa[0].z != 3) return 11;
    return 0;
}
