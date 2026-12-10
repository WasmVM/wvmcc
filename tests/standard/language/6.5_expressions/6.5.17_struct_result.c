/* LANG-6.5.17-02 — the result of the comma operator has the type and value of
 * the right operand, which may be a structure or union (C17 6.5.17p2). The
 * value must come through whole, whichever memory the object is in (#138). */

struct P {
    long x;
    long y;
};

union U {
    int i;
    long l;
};

static struct P g = {5, 6};

static long sum(struct P p)
{
    return p.x + p.y;
}

int main(void)
{
    struct P a = {1, 2};
    struct P b = {3, 4};
    struct P c;
    int n = 0;

    /* Automatic right operand; the left operand is evaluated. */
    c = (n++, b);
    if (c.x != 3 || c.y != 4 || n != 1) return 1;

    /* File-scope right operand. */
    c = (n++, g);
    if (c.x != 5 || c.y != 6 || n != 2) return 2;

    /* Copy-initialization. */
    struct P d = (n++, a);
    if (d.x != 1 || d.y != 2 || n != 3) return 3;

    /* A member read straight off the comma. */
    if ((n++, g).y != 6 || n != 4) return 4;

    /* Passed by value. */
    if (sum((n++, a)) != 3 || n != 5) return 5;

    /* Through a pointer on the right. */
    struct P *p = &g;
    c = (n++, *p);
    if (c.x != 5 || c.y != 6 || n != 6) return 6;

    /* Nested: the rightmost operand wins. */
    c = (a, b, g);
    if (c.x != 5 || c.y != 6) return 7;

    /* The sources are untouched. */
    if (a.x != 1 || b.x != 3 || g.x != 5) return 8;

    /* A union. */
    union U u;
    union U w;
    u.l = 0x1234567890L;
    w = (n++, u);
    if (w.l != 0x1234567890L || n != 7) return 9;

    return 0;
}
