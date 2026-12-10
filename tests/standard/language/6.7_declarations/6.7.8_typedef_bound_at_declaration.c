/* LANG-6.7.8-02 (#302) — a typedef-name denotes the typedef visible where it
 * is written (6.7.8p3, 6.2.1p4-p5): in the body of a typedef, file-scope
 * (o-rows) or block-scope (b5, b9), and in a member of a struct defined in a
 * block (b1, b8, b11), also when the typedef or the member is used where a
 * block-scope typedef of the same name hides that one. Before #302 the name
 * was looked up again where the type was used, and took the hiding typedef's
 * type. Exit code: the number of the first failed row.
 * Each row gives 7 (N2176): `a` of `s = {4, 0}` is 4 (6.7.9p17) and
 * sizeof(char[3]) is 3 (6.5.3.4p4). */

struct S { int a; long b; };
typedef struct S *SP2;
typedef SP2 SP3;        /* a file-scope typedef of a typedef */
struct K { SP3 p; };

/* A block object of the file-scope SP3. */
static int o3(void) {
    typedef char SP2[3];
    struct S s = {4, 0};
    SP3 q = &s;
    return q->a + (int)sizeof(SP2);
}
/* A file-scope member of type SP3. */
static int o4(void) {
    typedef char SP2[3];
    struct K k;
    struct S s = {4, 0};
    k.p = &s;
    return k.p->a + (int)sizeof(SP2);
}
/* A cast to SP3. */
static int o10(void) {
    struct S s = {4, 0};
    typedef char SP2[3];
    return ((SP3)&s)->a + (int)sizeof(SP2);
}
/* A member of a struct defined in a block, used in an inner block. */
static int b1(void) {
    struct H { SP2 p; } h;
    struct S s = {4, 0};
    h.p = &s;
    {
        typedef char SP2[3];
        return h.p->a + (int)sizeof(SP2);
    }
}
/* The same struct, copied in the inner block. */
static int b8(void) {
    struct S s = {4, 0};
    struct H { SP2 p; } h = { &s };
    {
        typedef char SP2[3];
        struct H h2 = h;
        return h2.p->a + (int)sizeof(SP2);
    }
}
/* The same struct, as a compound literal in the inner block. */
static int b11(void) {
    struct S s = {4, 0};
    struct H { SP2 p; };
    {
        typedef char SP2[3];
        return ((struct H){ &s }).p->a + (int)sizeof(SP2);
    }
}
/* A block-scope typedef of SP2, used in an inner block. */
static int b5(void) {
    typedef SP2 T;
    struct S s = {4, 0};
    {
        typedef char SP2[3];
        T q = &s;
        return q->a + (int)sizeof(SP2);
    }
}
/* The same, as a cast. */
static int b9(void) {
    typedef SP2 T;
    struct S s = {4, 0};
    {
        typedef char SP2[3];
        return ((T)&s)->a + (int)sizeof(SP2);
    }
}

int main(void) {
    if (o3() != 7) return 1;
    if (o4() != 7) return 2;
    if (o10() != 7) return 3;
    if (b1() != 7) return 4;
    if (b8() != 7) return 5;
    if (b11() != 7) return 6;
    if (b5() != 7) return 7;
    if (b9() != 7) return 8;
    return 0;
}
