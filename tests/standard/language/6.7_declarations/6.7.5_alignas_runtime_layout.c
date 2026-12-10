/* LANG-6.7.5-01, LANG-6.2.8-03/-04 (#169) — `_Alignas` is honoured at run time:
 * by struct layout (6.7.2.1p14, 6.7.5p6), by `sizeof`/`_Alignof` in executed
 * code (6.5.3.4), and by the placement of static and automatic objects
 * (6.2.8p1, 6.7.5p6). The translation-time values (checked by the
 * static-assert rows) must agree with what the program sees. Each group sets
 * one bit of the exit code when it is wrong: 1 member layout, 2 nested
 * struct, 4 file-scope static, 8 block-scope static, 16 automatic object,
 * 32 automatic struct with an over-aligned member, 64 _Alignas(type-name).
 * Single translation unit only. */
#include <stddef.h>
#include <stdint.h>

struct First { _Alignas(16) char c; };
struct S { char c; _Alignas(32) char buf[4]; };
struct Outer { char x; struct S s; };
struct ByType { char c; _Alignas(double) char d; };

_Static_assert(_Alignof(struct First) == 16, "translation time: First");
_Static_assert(sizeof(struct S) == 64 && offsetof(struct S, buf) == 32, "translation time: S");

static _Alignas(64) char gbuf[8];
static char gpad = 1;                 /* a neighbour that would shift an unaligned gbuf2 */
static _Alignas(32) int gbuf2[2];

static int mod(const void *p, unsigned long a) { return (int)((uintptr_t)p % a); }

/* Kept out of main so the over-aligned automatic objects live in a frame of
 * their own; `volatile` keeps the reads in executed code. */
static int automatic(void)
{
    int bad = 0;
    char before = 1;
    _Alignas(32) char lbuf[4];
    char after = 2;
    struct S s;
    lbuf[0] = before; s.buf[0] = after;
    if (mod(lbuf, 32) != 0 || lbuf[0] != 1) bad |= 16;
    if (mod(&s, 32) != 0 || mod(s.buf, 32) != 0 || s.buf[0] != 2) bad |= 32;
    return bad;
}

int main(void)
{
    int bad = 0;
    volatile size_t a, z, o;

    a = _Alignof(struct First); z = sizeof(struct First);
    if (a != 16 || z != 16) bad |= 1;
    a = _Alignof(struct S); z = sizeof(struct S); o = offsetof(struct S, buf);
    if (a != 32 || z != 64 || o != 32) bad |= 1;

    a = _Alignof(struct Outer); z = sizeof(struct Outer); o = offsetof(struct Outer, s);
    if (a != 32 || z != 96 || o != 32) bad |= 2;

    if (mod(gbuf, 64) != 0 || mod(gbuf2, 32) != 0 || gpad != 1) bad |= 4;

    static _Alignas(64) char sbuf[3];
    if (mod(sbuf, 64) != 0) bad |= 8;

    bad |= automatic();

    a = _Alignof(struct ByType); o = offsetof(struct ByType, d);
    if (a != _Alignof(double) || o != _Alignof(double)) bad |= 64;

    return bad;
}
