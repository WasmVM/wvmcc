/* LANG-6.5.2.3-01/-02 — 6.5.2.3p3,p4 (ISO C17): `.` and `->` apply to a
 * member whose type is a typedef'd struct or union exactly as to one spelled
 * `struct`/`union` (#262). Exit: each -DROW=n returns 0 when the value equals
 * host cc's (shown in the row's comment), else 1. */
typedef struct { int a, b; } S;
typedef struct { S in; int z; } S2;
struct N3 { S in; int z; };
typedef struct T { int a, b; } T;
struct N { T in; int z; };
typedef union { int i; } U;
struct M { U u; };
struct P { S *pin; S arr[2]; const S cin; };
typedef S S_alias;
struct Q { S_alias in; };
union UU { S in; int z; };

int main(void) {
#if ROW == 1    /* typedef'd outer struct: 2 */
    S2 v = {{1, 2}, 3};
    return v.in.b == 2 ? 0 : 1;
#elif ROW == 2  /* `->` on the outer pointer: 2 */
    S2 v = {{1, 2}, 3};
    S2 *p = &v;
    return p->in.b == 2 ? 0 : 1;
#elif ROW == 3  /* non-typedef outer struct: 2 */
    struct N3 v = {{1, 2}, 3};
    return v.in.b == 2 ? 0 : 1;
#elif ROW == 4  /* tagged typedef `typedef struct T {...} T;` as member: 2 */
    struct N v = {{1, 2}, 3};
    return v.in.b == 2 ? 0 : 1;
#elif ROW == 5  /* typedef'd union member: 5 */
    struct M m = {{5}};
    return m.u.i == 5 ? 0 : 1;
#elif ROW == 6  /* pointer member of typedef'd type, `->`: 8 */
    S s = {7, 8};
    struct P v = {&s, {{1, 2}, {3, 4}}, {5, 6}};
    return v.pin->b == 8 ? 0 : 1;
#elif ROW == 7  /* const-qualified member of typedef'd type: 6 */
    S s = {7, 8};
    struct P v = {&s, {{1, 2}, {3, 4}}, {5, 6}};
    return v.cin.b == 6 ? 0 : 1;
#elif ROW == 8  /* typedef of a typedef as member type: 9 */
    struct Q q = {{1, 9}};
    return q.in.b == 9 ? 0 : 1;
#elif ROW == 9  /* store through the member, then read: 11 */
    S2 v = {{1, 2}, 3};
    v.in.b = 11;
    return v.in.b == 11 ? 0 : 1;
#elif ROW == 10 /* `->` on the address of the member: 2 */
    S2 v = {{1, 2}, 3};
    return (&v.in)->b == 2 ? 0 : 1;
#elif ROW == 11 /* outer union: 4 */
    union UU u;
    u.in.a = 4;
    return u.in.a == 4 ? 0 : 1;
#elif ROW == 12 /* both members in one expression: 21 */
    S2 v = {{1, 2}, 3};
    return v.in.a + v.in.b * 10 == 21 ? 0 : 1;
#elif ROW == 13 /* postfix ++ on the inner member: 3 */
    S2 v = {{1, 2}, 3};
    v.in.b++;
    return v.in.b == 3 ? 0 : 1;
#else
    return 1;
#endif
}
