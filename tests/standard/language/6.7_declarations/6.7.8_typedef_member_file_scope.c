/* LANG-6.7.8-02 (#302) — a member of a struct defined at file scope has the
 * type its typedef-name denoted where the member was declared (6.2.1p5), also
 * when it is used inside a block that declares a typedef of the same name: the
 * block-scope typedef hides the file-scope one only within the block (6.2.1p4).
 * Before #302 the member took the block-scope typedef's type there. Exit code:
 * the number of the first failed row.
 * Each row gives 7 (N2176): `a` of `s = {4, 0}` is 4 (6.7.9p17) and
 * sizeof(char[3]) is 3 (6.5.3.4p4). */

struct S { int a; long b; };
typedef struct S *SP2;
struct G { SP2 p; };

/* The block typedef before the member's use. */
static int r1(void) {
    typedef char SP2[3];
    struct G g;
    struct S s = {4, 0};
    g.p = &s;
    return g.p->a + (int)sizeof(SP2);
}
/* The block typedef between two uses of the member. */
static int r2(void) {
    struct G g;
    struct S s = {4, 0};
    g.p = &s;
    typedef char SP2[3];
    return g.p->a + (int)sizeof(SP2);
}
/* The block typedef in an inner block. */
static int r3(void) {
    struct G g;
    struct S s = {4, 0};
    g.p = &s;
    {
        typedef char SP2[3];
        return g.p->a + (int)sizeof(SP2);
    }
}
/* A member of a union defined at file scope. */
union U { SP2 p; long x; };
static int b4(void) {
    typedef char SP2[3];
    union U u;
    struct S s = {4, 0};
    u.p = &s;
    return u.p->a + (int)sizeof(SP2);
}
/* Control: a block typedef of another name. */
static int r4(void) {
    typedef char SQ[3];
    struct G g;
    struct S s = {4, 0};
    g.p = &s;
    return g.p->a + (int)sizeof(SQ);
}

int main(void) {
    if (r1() != 7) return 1;
    if (r2() != 7) return 2;
    if (r3() != 7) return 3;
    if (r4() != 7) return 4;
    if (b4() != 7) return 5;
    return 0;
}
