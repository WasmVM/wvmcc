/* 6.7.2.1_anonymous_member_init_block.c — LANG-6.7.2.1-09 (#197). Verify=exit.
 * Block-scope initializers. 6.7.2.1p13: an anonymous struct or union member is
 * a member of the containing type, and its members are members of it too. So
 * in an initializer the anonymous member takes one position, in declaration
 * order (6.7.9p17), and a designator may name a member inside it, after which
 * values continue inside it and then outward. R1-R14 compiled before #197 and
 * placed values in the wrong members; R15-R17 already worked and guard against
 * a regression. One row per line. */
struct E { int a; struct { int p, q; }; int z; };           /* anonymous member in the middle */
struct F { struct { int p, q; }; int z; };                  /* first */
struct G { int a; int z; union { int u; long w; }; };       /* anonymous union last */
struct H { int a; struct { int p; struct { int r, s; }; }; int z; };  /* nested */
union V { struct { int p, q; }; long l; };
struct In { int x, y; };

int main(void) {
    { struct E e = { 1, 2 }; if (e.a != 1 || e.p != 2 || e.q != 0 || e.z != 0) return 1; }           /* R1 */
    { struct E e = { 1, 2, 3, 4 }; if (e.p != 2 || e.q != 3 || e.z != 4) return 2; }                   /* R2 */
    { struct E e = { 1, { 2, 3 }, 4 }; if (e.p != 2 || e.q != 3 || e.z != 4) return 3; }               /* R3 */
    { struct E e = { .p = 5, .z = 6 }; if (e.a != 0 || e.p != 5 || e.z != 6) return 4; }               /* R4 */
    { struct E e = { .q = 7, 8 }; if (e.q != 7 || e.z != 8) return 5; }                                /* R5 */
    { struct E e = { .p = 7, 8, 9 }; if (e.p != 7 || e.q != 8 || e.z != 9) return 6; }                 /* R6 */
    { struct F f = { 1, 2, 3 }; if (f.p != 1 || f.q != 2 || f.z != 3) return 7; }                      /* R7 */
    { struct G g = { 1, 2, 3 }; if (g.a != 1 || g.z != 2 || g.u != 3) return 8; }                      /* R8 */
    { struct G g = { .u = 9 }; if (g.u != 9) return 9; }                                               /* R9 */
    { struct G g = { .w = 9 }; if (g.w != 9) return 10; }                                              /* R10 */
    { struct H h = { 1, 2, 3, 4, 5 }; if (h.p != 2 || h.r != 3 || h.s != 4 || h.z != 5) return 11; }   /* R11 */
    { struct H h = { .s = 4, 5 }; if (h.s != 4 || h.z != 5) return 12; }                               /* R12 */
    { struct H h = { .r = 3, 4, 5 }; if (h.r != 3 || h.s != 4 || h.z != 5) return 13; }                /* R13 */
    { union V v = { 1, 2 }; if (v.p != 1 || v.q != 2) return 14; }                                     /* R14 */
    { union V v = { .l = 7 }; if (v.l != 7) return 15; }                                               /* R15 */
    { struct E e = { .z = 1, .a = 2 }; if (e.z != 1 || e.a != 2) return 16; }                         /* R16 */
    { struct In n = { .y = 1 }; if (n.x != 0 || n.y != 1) return 17; }                                /* R17 */
    return 0;
}
