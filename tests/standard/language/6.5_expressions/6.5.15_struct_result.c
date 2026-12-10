/* LANG-6.5.15-06 — when the second and third operands of `?:` have the same
 * structure or union type, the result has that type and is the value of the
 * evaluated operand (C17 6.5.15p3, p5). The chosen object may live in either
 * memory, or be a temporary; the value must come through whole (#138). */

struct P {
    long x;
    long y;
};

union U {
    int i;
    long l;
};

static struct P g = {5, 6};
static struct P h = {7, 8};

static struct P make(long x, long y)
{
    struct P r;
    r.x = x;
    r.y = y;
    return r;
}

static long sum(struct P p)
{
    return p.x + p.y;
}

int main(void)
{
    struct P a = {1, 2};
    struct P b = {3, 4};
    struct P c;
    int t = 1;
    int f = 0;

    /* Both operands automatic. */
    c = t ? a : b;
    if (c.x != 1 || c.y != 2) return 1;
    c = f ? a : b;
    if (c.x != 3 || c.y != 4) return 2;

    /* Both operands file-scope. */
    c = t ? g : h;
    if (c.x != 5 || c.y != 6) return 3;
    c = f ? g : h;
    if (c.x != 7 || c.y != 8) return 4;

    /* One operand in each memory, each way round. */
    c = t ? a : h;
    if (c.x != 1 || c.y != 2) return 5;
    c = f ? a : h;
    if (c.x != 7 || c.y != 8) return 6;

    /* Copy-initialization from the conditional. */
    struct P d = f ? a : g;
    if (d.x != 5 || d.y != 6) return 7;

    /* A member read straight off the conditional. */
    if ((t ? a : b).x != 1 || (f ? a : b).y != 4) return 8;
    if ((t ? g : b).y != 6) return 9;

    /* Passed by value. */
    if (sum(t ? a : g) != 3 || sum(f ? a : g) != 11) return 10;

    /* An operand that is a temporary: a returned struct. */
    c = t ? make(9, 10) : b;
    if (c.x != 9 || c.y != 10) return 11;
    c = f ? a : make(11, 12);
    if (c.x != 11 || c.y != 12) return 12;

    /* Through a pointer. */
    struct P *p = &g;
    c = t ? *p : b;
    if (c.x != 5 || c.y != 6) return 13;

    /* Only the chosen operand's object is read; neither is written. */
    if (a.x != 1 || b.x != 3 || g.x != 5 || h.x != 7) return 14;

    /* A union. */
    union U u;
    union U v;
    union U w;
    u.l = 0x1234567890L;
    v.l = 0x0FEDCBA987L;
    w = t ? u : v;
    if (w.l != 0x1234567890L) return 15;
    w = f ? u : v;
    if (w.l != 0x0FEDCBA987L) return 16;

    return 0;
}
