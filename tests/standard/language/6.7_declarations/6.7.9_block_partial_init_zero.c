/* 6.7.9_block_partial_init_zero.c — LANG-6.7.9-12 (#223). Verify=exit.
 * 6.7.9p21: when a brace-enclosed list has fewer initializers than an
 * automatic aggregate has subobjects, the rest are initialized as objects
 * with static storage duration are, i.e. to zero. dirty() first fills the
 * stack with 0x55 so a subobject that is not set shows it. Expected values
 * are what host cc produces. */
#include <string.h>

struct T { int a; int b; int c; int d; };
union U { int i; long long l; };
struct In { int x; int y[3]; };
struct O { int k; struct In in; double d; };
struct B { int p:3; int q:5; int r; };

static int dirty(void) {
    volatile unsigned char x[1024];
    for (int i = 0; i < 1024; i++) x[i] = 0x55;
    return x[7];
}

static int partial(void) {
    struct T t = { 7 };
    int arr[4] = { 1 };
    union U u = { 3 };
    struct O o = { 1, { 2 } };
    struct B b = { 1 };
    struct T z = { 0 };
    struct T des = { .c = 3 };
    struct T sa[2] = { { 1 } };
    int unk[] = { [3] = 4 };
    struct T *cl = &(struct T){ 9 };
    unsigned unit;
    if (t.a != 7 || t.b || t.c || t.d) return 1;
    if (arr[0] != 1 || arr[1] || arr[2] || arr[3]) return 2;
    if (u.l != 3) return 3;
    if (o.k != 1 || o.in.x != 2 || o.in.y[0] || o.in.y[1] || o.in.y[2] || o.d != 0.0) return 4;
    memcpy(&unit, &b, sizeof unit);       /* the bits no field covers too */
    if (b.p != 1 || b.q || b.r || unit != 1) return 5;
    if (z.a || z.b || z.c || z.d) return 6;
    if (des.a || des.b || des.c != 3 || des.d) return 7;
    if (sa[0].a != 1 || sa[0].b || sa[0].c || sa[0].d || sa[1].a || sa[1].b || sa[1].c || sa[1].d) return 8;
    if (sizeof unk != 4 * sizeof(int) || unk[0] || unk[1] || unk[2] || unk[3] != 4) return 9;
    if (cl->a != 9 || cl->b || cl->c || cl->d) return 10;
    return 0;
}

static int controls(void) {
    struct T full = { 1, 2, 3, 4 };
    char s[8] = "ab";
    if (full.a != 1 || full.b != 2 || full.c != 3 || full.d != 4) return 21;
    if (s[0] != 'a' || s[1] != 'b' || s[2] || s[7]) return 22;
    return 0;
}

int main(void) {
    int r;
    dirty();
    r = partial();
    if (r) return r;
    dirty();
    return controls();
}
