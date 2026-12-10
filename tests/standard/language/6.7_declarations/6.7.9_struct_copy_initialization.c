/* LANG-6.7.9-08 — the initializer for a structure or union object may be a
 * single expression of compatible (struct/union) type; the object takes that
 * value (C17 6.7.9p13). */
struct P {
    int x;
    int y;
};

union U {
    int i;
    long l;
};

static struct P gs = {5, 6};

static int init_from_param(struct P p) {
    struct P c = p;
    return c.x == 5 && c.y == 6;
}

static struct P make(void) {
    struct P r;
    r.x = 3;
    r.y = 4;
    return r;
}

int main(void) {
    struct P a = {1, 2};
    struct P b = a; /* initialized from a compatible-type lvalue */
    if (b.x != 1 || b.y != 2) return 1;

    struct P c = make(); /* initialized from a compatible-type rvalue */
    if (c.x != 3 || c.y != 4) return 2;

    union U u;
    u.i = 9;
    union U v = u; /* union copy-initialization */
    if (v.i != 9) return 3;

    /* Initialized through a pointer, to an automatic and to a file-scope
     * object: the copy has to read the right memory either way (#139). */
    struct P *p = &a;
    struct P d = *p;
    if (d.x != 1 || d.y != 2) return 4;
    p = &gs;
    struct P e = *p;
    if (e.x != 5 || e.y != 6) return 5;

    /* Initialized from a by-value parameter (#139). */
    if (!init_from_param(gs)) return 6;

    return 0;
}
