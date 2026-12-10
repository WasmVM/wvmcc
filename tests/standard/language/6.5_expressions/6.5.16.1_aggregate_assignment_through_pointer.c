/* LANG-6.5.16.1-07 — simple assignment of a struct or union stores the whole
 * object into the object designated by the left operand (C17 6.5.16.1p2).
 * Either side may be a named object or an object reached through a pointer,
 * and that pointer may name a file-scope object or an automatic one; the copy
 * has to land in the right memory in every combination (#139). */

struct P {
    long x;
    long y;
};

struct W {
    struct P in;
    int tail;
};

union U {
    int i;
    long l;
};

static struct P g = {5, 6};
static struct P gdst;
static struct W gw;

/* A by-value parameter holds the caller's copy, whichever memory that copy is
 * in; assigning from it copies through that address. */
static int from_param(struct P p)
{
    struct P c = {0, 0};
    c = p;
    return c.x == 5 && c.y == 6;
}

/* Through a pointer parameter, which can name either memory. */
static int through_ptr(struct P *p, long x, long y)
{
    struct P c = {0, 0};
    c = *p;
    return c.x == x && c.y == y;
}

int main(void)
{
    struct P l = {7, 8};
    struct P c = {0, 0};
    struct P d = {0, 0};
    struct P *p;
    struct P *q;

    /* Source through a pointer to a file-scope object. */
    p = &g;
    c = *p;
    if (c.x != 5 || c.y != 6) return 1;

    /* Source through a pointer to an automatic object. */
    p = &l;
    c = *p;
    if (c.x != 7 || c.y != 8) return 2;

    /* Source is a by-value parameter. */
    if (!from_param(g)) return 3;
    if (!through_ptr(&g, 5, 6) || !through_ptr(&l, 7, 8)) return 4;

    /* Destination through a pointer to a file-scope object. */
    q = &gdst;
    *q = l;
    if (gdst.x != 7 || gdst.y != 8) return 5;

    /* Destination through a pointer to an automatic object. */
    q = &d;
    *q = g;
    if (d.x != 5 || d.y != 6) return 6;

    /* Both sides through pointers, file-scope <- automatic. */
    gdst.x = 0;
    gdst.y = 0;
    q = &gdst;
    p = &l;
    *q = *p;
    if (gdst.x != 7 || gdst.y != 8) return 7;

    /* Both sides through pointers, automatic <- file-scope. */
    d.x = 0;
    d.y = 0;
    q = &d;
    p = &g;
    *q = *p;
    if (d.x != 5 || d.y != 6) return 8;

    /* A member reached by arrow, as destination and as source. */
    struct W *w = &gw;
    w->in = l;
    if (gw.in.x != 7 || gw.in.y != 8) return 9;
    c.x = 0;
    c.y = 0;
    c = w->in;
    if (c.x != 7 || c.y != 8) return 10;

    /* The sources are untouched by all of the above. */
    if (l.x != 7 || l.y != 8 || g.x != 5 || g.y != 6) return 11;

    /* A union copies the same way. */
    union U u;
    union U v;
    union U *pu = &u;
    u.l = 0x1234567890L;
    v.l = 0;
    v = *pu;
    if (v.l != 0x1234567890L) return 12;

    /* The value of the assignment is the left operand's object, so it chains. */
    d.x = 0;
    d.y = 0;
    q = &d;
    c = (*q = g);
    if (d.x != 5 || d.y != 6 || c.x != 5 || c.y != 6) return 13;

    return 0;
}
