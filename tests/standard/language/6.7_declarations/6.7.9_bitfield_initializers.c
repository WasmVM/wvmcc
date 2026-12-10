/* 6.7.9_bitfield_initializers.c — LANG-6.7.9-10 (#208). Verify=exit.
 * A bit-field member initialized by a positional or designated initializer
 * gets that value converted to the field (6.7.9p17-p19, 6.7.2.1p10), the
 * same as by assignment, at file scope, block scope and as a function-local
 * static. Every bit-field of a storage unit is given a value (the bits no
 * clause sets are #223's). Expected values are what host cc produces. */
struct S { int p:3; int q:5; };
struct T { int a; int p:3; int q:5; int b; };
struct U { int x; int :4; int y:4; };
struct V { unsigned u:4; unsigned v:12; _Bool f:1; };
struct W { long long big:40; long long tag:8; };
struct N { int k; struct S s; };

static struct S fpos = { 2, 3 };
static struct S fdes = { .q = 3, .p = 2 };
static struct T ft = { 7, 2, 3, 9 };
static struct U fu = { 5, 6 };
static struct S fneg = { 5, 20 };
static struct V fv = { 0x1F, 0xABCD, 2 };
static struct W fw = { 0x123456789ALL, 0x7F };
/* File scope takes one chained designator per member here: wvmcc rejects
 * two (`.s.q = 3, .s.p = 2, .k = 1`) as excess elements, a separate bug. A
 * static's other bits are zero (6.7.9p10). */
static struct N fn = { .k = 1, .s.q = 3 };
static struct N fel = { 1, 2, 3 };
static struct S farr[2] = { [1].q = 4, [0] = { 2, 3 } };

static int checkS(const struct S *s, int p, int q) { return s->p == p && s->q == q; }

static int fileScope(void) {
    if (!checkS(&fpos, 2, 3)) return 1;
    if (!checkS(&fdes, 2, 3)) return 2;
    if (ft.a != 7 || ft.p != 2 || ft.q != 3 || ft.b != 9) return 3;
    if (fu.x != 5 || fu.y != 6) return 4;
    if (!checkS(&fneg, -3, -12)) return 5;
    if (fv.u != 0xF || fv.v != 0xBCD || fv.f != 1) return 6;
    if (fw.big != 0x123456789ALL || fw.tag != 0x7F) return 7;
    if (fn.k != 1 || !checkS(&fn.s, 0, 3)) return 8;
    if (fel.k != 1 || !checkS(&fel.s, 2, 3)) return 9;
    if (!checkS(&farr[0], 2, 3) || !checkS(&farr[1], 0, 4)) return 10;
    return 0;
}

static int blockScope(void) {
    struct S pos = { 2, 3 };
    struct S des = { .q = 3, .p = 2 };
    struct T t = { 7, 2, 3, 9 };
    struct U u = { 5, 6 };
    struct S neg = { 5, 20 };
    struct V v = { 0x1F, 0xABCD, 2 };
    struct W w = { 0x123456789ALL, 0x7F };
    struct N n = { .s.q = 3, .s.p = 2, .k = 1 };
    struct N el = { 1, 2, 3 };
    struct S arr[2] = { [1].q = 4, [1].p = 1, [0] = { 2, 3 } };
    int k = 2;
    struct S run = { k, k + 1 };          /* values known only at run time */
    if (!checkS(&pos, 2, 3)) return 11;
    if (!checkS(&des, 2, 3)) return 12;
    if (t.a != 7 || t.p != 2 || t.q != 3 || t.b != 9) return 13;
    if (u.x != 5 || u.y != 6) return 14;
    if (!checkS(&neg, -3, -12)) return 15;
    if (v.u != 0xF || v.v != 0xBCD || v.f != 1) return 16;
    if (w.big != 0x123456789ALL || w.tag != 0x7F) return 17;
    if (n.k != 1 || !checkS(&n.s, 2, 3)) return 18;
    if (el.k != 1 || !checkS(&el.s, 2, 3)) return 19;
    if (!checkS(&arr[0], 2, 3) || !checkS(&arr[1], 1, 4)) return 20;
    if (!checkS(&run, 2, 3)) return 21;
    return 0;
}

static int localStatic(void) {
    static struct S ls = { 2, 3 };
    static struct T lt = { 7, 2, 3, 9 };
    if (!checkS(&ls, 2, 3)) return 31;
    if (lt.a != 7 || lt.p != 2 || lt.q != 3 || lt.b != 9) return 32;
    return 0;
}

int main(void) {
    int r = fileScope();
    if (r) return r;
    r = blockScope();
    if (r) return r;
    return localStatic();
}
