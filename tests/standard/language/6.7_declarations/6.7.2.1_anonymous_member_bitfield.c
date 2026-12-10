/* 6.7.2.1_anonymous_member_bitfield.c — LANG-6.7.2.1-09 (#224). Verify=exit.
 * 6.7.2.1p13: the members of an anonymous struct or union are members of
 * the containing type; a bit-field among them keeps its own bits of the
 * storage unit (6.7.2.1p10, p11) when read, assigned and compound-assigned,
 * through `.` and `->`, also two anonymous levels down. Values are set by
 * assignment only (initialization is #208's). Expected values and storage
 * bytes are what host cc produces. */
#include <string.h>

struct A { int a; struct { int p:3; int q:5; }; int b; };
struct U { int a; union { struct { unsigned lo:4, hi:4; }; unsigned char byte; }; };
struct N { int a; struct { int x; struct { int m:6; int n:10; }; }; };
struct D { int a; int p:3; int q:5; int b; };      /* control: direct */

static unsigned raw4(const void *v) { unsigned r; memcpy(&r, v, 4); return r; }

int main(void) {
    struct A s; memset(&s, 0, sizeof s);
    s.p = 2; s.q = 3;
    if (s.p != 2 || s.q != 3 || raw4((char *)&s + 4) != 0x1a) return 1;
    s.p += 1; s.q |= 8; s.q <<= 1;
    if (s.p != 3 || s.q != -10 || raw4((char *)&s + 4) != 0xb3) return 2;
    struct A *ps = &s;
    ps->p = -1; ps->q -= 2;
    if (ps->p != -1 || ps->q != -12 || raw4((char *)&s + 4) != 0xa7 || s.a || s.b) return 3;

    struct U u; memset(&u, 0, sizeof u);
    u.lo = 5; u.hi = 10;
    if (u.lo != 5 || u.hi != 10 || u.byte != 0xa5) return 4;
    u.hi ^= 3; u.lo++;
    if (u.lo != 6 || u.hi != 9 || u.byte != 0x96) return 5;

    struct N n; memset(&n, 0, sizeof n);
    n.m = 20; n.n = 300; n.x = 7;
    if (n.x != 7 || n.m != 20 || n.n != 300 || raw4((char *)&n + 8) != 0x4b14) return 6;
    n.n -= 100; n.m *= 2;
    if (n.m != -24 || n.n != 200 || raw4((char *)&n + 8) != 0x3228) return 7;

    struct D d; memset(&d, 0, sizeof d);
    d.p = 2; d.q = 3; d.q += 4;
    if (d.p != 2 || d.q != 7 || raw4((char *)&d + 4) != 0x3a) return 8;
    return 0;
}
