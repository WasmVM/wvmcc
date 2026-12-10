/* LANG-6.5.2.3-01 — `.` member access yields the member value/lvalue with
 * qualifier propagation (ISO C17 6.5.2.3p3). */

struct point { int x; int y; };

/* Returned by value, so their members are read out of the sret buffer rather
 * than a named object. */
struct pair { struct point a, b; };
static struct point make_point(void) { struct point p; p.x = 3; p.y = 7; return p; }
static struct pair  make_pair(void)  { struct pair r; r.a = make_point(); r.b = make_point(); return r; }

int main(void)
{
    struct point p = { 3, 7 };

    /* member value */
    if (p.x != 3) return 1;
    if (p.y != 7) return 2;

    /* member designator is an lvalue: it can be assigned through */
    p.x = 11;
    if (p.x != 11) return 3;

    /* qualifier propagation: a const struct yields a const member.
     * Reading is still fine. */
    const struct point cp = { 5, 9 };
    if (cp.x != 5) return 4;
    if (cp.y != 9) return 5;

    /* 6.5.2.3p3: the left operand names a structure, and nothing says it has to
     * be a named object. A struct returned by value is one too, and its member
     * is read the same way. wvmcc puts that return in a buffer in this frame,
     * and the member read used to look for it in the wrong memory and go out of
     * bounds (#137). */
    if (make_point().x != 3) return 6;
    if (make_point().y != 7) return 7;
    { struct point q = make_point();      /* the same value, reached by a copy */
      if (q.x != make_point().x) return 8; }

    /* Nested one level: a member of a member of a returned struct. */
    if (make_pair().a.x != 3) return 9;
    if (make_pair().b.y != 7) return 10;

    return 0;
}
