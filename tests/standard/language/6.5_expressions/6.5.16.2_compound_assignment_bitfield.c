/* LANG-6.5.16.2-03 — `E1 op= E2` on a bit-field member changes only that
 * member, and yields that member's value (ISO C17 6.5.16.2p3 with 6.7.2.1p10:
 * a bit-field is an object of the declared width; the assignment converts to
 * the type of the left operand, which here means the field's width).
 *
 * Regression guard for #125. Compound assignment satisfies its "evaluate the
 * lvalue once" requirement (6.5.16.2p3) by caching the lvalue's address and
 * rewriting through it; the rewrite used to produce a plain dereference, which
 * is not a member access, so the bit-field read-modify-write path never ran.
 * The whole storage unit was loaded, operated on and stored:
 *
 *     struct { unsigned a:3, b:5, c:8; } s = {1, 9, 200};
 *     s.a *= 3;     =>  a=3  b=27  c=88     (neighbours mangled)
 *     s.b += 1;     =>  a=2  b=9   c=200    (added to the wrong field)
 *     v = (s.b += 1);  =>  v = 51274        (the raw unit, not the field)
 *
 * `s.b = s.b + 1`, `s.b++` and plain reads were unaffected — only the compound
 * operators, which is why the value semantics row (LANG-6.7.2.1-07) missed it.
 * The lowest field looked correct for inputs whose carry stayed inside it. */

struct U { unsigned a : 3; unsigned b : 5; unsigned c : 8; };
struct I { int a : 3; int b : 5; };
struct P { unsigned pad : 4; unsigned f : 4; };
struct L { unsigned long a : 40; unsigned long b : 20; };

static struct U gu;
static struct I gi;
static struct P gp;
static struct L gl;
static struct U garr[2];

static int calls;
static int zero(void) { ++calls; return 0; }

#define SET3 gu.a = 1, gu.b = 9, gu.c = 200
#define KEPT(A, B, C) (gu.a == (A) && gu.b == (B) && gu.c == (C))

int main(void)
{
    struct U lu;
    struct U *pu = &gu;
    unsigned v;

    /* Every operator, on the lowest field: neighbours must not move. */
    SET3; gu.a += 1;  if (!KEPT(2, 9, 200)) return 1;
    SET3; gu.a -= 1;  if (!KEPT(0, 9, 200)) return 2;
    SET3; gu.a *= 3;  if (!KEPT(3, 9, 200)) return 3;
    SET3; gu.a /= 2;  if (!KEPT(0, 9, 200)) return 4;
    SET3; gu.a %= 2;  if (!KEPT(1, 9, 200)) return 5;
    SET3; gu.a <<= 1; if (!KEPT(2, 9, 200)) return 6;
    SET3; gu.a >>= 1; if (!KEPT(0, 9, 200)) return 7;
    SET3; gu.a &= 2;  if (!KEPT(0, 9, 200)) return 8;
    SET3; gu.a |= 4;  if (!KEPT(5, 9, 200)) return 9;
    SET3; gu.a ^= 5;  if (!KEPT(4, 9, 200)) return 10;

    /* A carry out of the field truncates to the field, and stays in it. */
    gu.a = 7; gu.b = 9; gu.c = 200;
    gu.a += 1;
    if (!KEPT(0, 9, 200)) return 11;

    /* Fields above the lowest: the operation must reach the right one. */
    SET3; gu.b += 1;  if (!KEPT(1, 10, 200)) return 12;
    SET3; gu.c += 1;  if (!KEPT(1, 9, 201)) return 13;
    SET3; gu.b <<= 1; if (!KEPT(1, 18, 200)) return 14;

    /* Every storage class and access path. */
    lu.a = 1; lu.b = 9; lu.c = 200;
    lu.b += 1;
    if (!(lu.a == 1 && lu.b == 10 && lu.c == 200)) return 15;

    SET3; pu->b += 1;
    if (!KEPT(1, 10, 200)) return 16;

    garr[0].a = 1; garr[0].b = 9; garr[0].c = 200;
    garr[1].a = 2; garr[1].b = 3; garr[1].c = 4;
    garr[0].b += 1;
    if (!(garr[0].a == 1 && garr[0].b == 10 && garr[0].c == 200)) return 17;
    if (!(garr[1].a == 2 && garr[1].b == 3 && garr[1].c == 4)) return 18;

    /* A field that follows named padding, a signed field, and a 64-bit unit. */
    gp.pad = 5; gp.f = 2;  gp.f += 1;
    if (!(gp.pad == 5 && gp.f == 3)) return 19;

    gi.a = 1; gi.b = 9;  gi.b += 1;
    if (!(gi.a == 1 && gi.b == 10)) return 20;
    gi.a = 1; gi.b = 9;  gi.a -= 3;      /* 1-3 = -2, fits a signed 3-bit field */
    if (!(gi.a == -2 && gi.b == 9)) return 21;

    gl.a = 1; gl.b = 9;  gl.b += 1;
    if (!(gl.a == 1 && gl.b == 10)) return 22;

    /* The value of the expression is the field's value, not the unit's. */
    SET3; v = (gu.b += 1);
    if (v != 10 || !KEPT(1, 10, 200)) return 23;
    gu.a = 6; gu.b = 9; gu.c = 200;
    v = (gu.a += 3);                     /* 6+3 = 9, truncated to 3 bits = 1 */
    if (v != 1 || !KEPT(1, 9, 200)) return 24;

    /* 6.5.16.2p3 still holds: the lvalue is evaluated once. */
    calls = 0;
    garr[0].a = 1; garr[0].b = 9; garr[0].c = 200;
    garr[zero()].b += 1;
    if (calls != 1) return 25;
    if (!(garr[0].a == 1 && garr[0].b == 10 && garr[0].c == 200)) return 26;

    return 0;
}
