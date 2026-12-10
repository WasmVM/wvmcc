/* LANG-6.7.8-02 (#295) — a typedef name declared at block scope denotes its
 * own type for the rest of the block (6.7.8p3, 6.2.1p4), also when it shadows
 * a file-scope typedef (6.2.3p1). Codegen resolves typedef names after the
 * block's scope has closed; before #295 it then fell back to file scope, so an
 * array, pointer or struct typedef declared in a block got no type, or the
 * file-scope typedef's, also as the type of a member of a struct defined in
 * the block. (A typedef of a plain arithmetic type was not affected:
 * the parser rewrites its uses.) Exit code: the number of the first failed
 * row. */

typedef int U[2];
struct S { int a; long b; };

static int v01(void) { typedef int T[4]; T x; x[0] = 1; return sizeof(T) + x[0]; }
static int v04(void) { typedef int U[4]; return sizeof(U); }
static int v05(void) { typedef int T[4]; T x; return sizeof x; }
static int v06(int n) { typedef int R[4]; R a[n]; a[2][1] = 7; return a[2][1] + sizeof a; }
static int v07(void) {
    typedef int R[4];
    int b[3][4] = {{0}};
    R *p = b;
    p[2][1] = 5;
    return p[2][1] + sizeof *p;
}
static int w01(void) {
    typedef struct S *SP;
    struct S s = {3, 4};
    SP p = &s;
    return p->a + (int)p->b + (int)sizeof(SP);
}
static int w02(void) { typedef struct { int a; long b; } S2; S2 s; s.a = 5; return s.a + (int)sizeof s; }
static int w03(void) { typedef int *IP; int v = 9; IP p = &v; return *p + (int)sizeof(IP); }
static int w04(void) { typedef struct { char c; long l; } S3; return (int)_Alignof(S3); }
static int w05(void) {
    typedef struct S *SP;
    struct H { SP p; } h;   /* a member of a block-scope typedef type */
    struct S s = {7, 0};
    h.p = &s;
    return h.p->a + (int)sizeof h;
}

int main(void) {
    if (v01() != 17) return 1;
    if (v04() != 16) return 2;   /* not the file-scope U's 8 */
    if (v05() != 16) return 3;
    if (v06(3) != 55) return 4;
    if (v07() != 21) return 5;
    if (w01() != 15) return 6;
    if (w02() != 21) return 7;
    if (w03() != 17) return 8;
    if (w04() != 8) return 9;
    if (w05() != 15) return 10;
    U u;
    if (sizeof u != 8) return 11;   /* the file-scope U is unchanged */
    return 0;
}
