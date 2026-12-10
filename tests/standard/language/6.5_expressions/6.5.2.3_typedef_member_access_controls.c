/* LANG-6.5.2.3-01/-02 controls (#262): forms that already work and must keep
 * working once a typedef'd member has struct type in sema — an array member,
 * members spelled `struct I2 {...}`, struct assignment and initialization from
 * the member, sizeof of the member, and taking its address into a declared
 * pointer. Exit: 0 when every value equals host cc's, else the failing check. */
typedef struct { int a, b; } S;
typedef struct { S in; int z; } S2;
struct P { S *pin; S arr[2]; };
struct I2c { struct I2 { int a, b; } in; int z; };
typedef struct { struct I3 { int a, b; } in; int z; } S4;

int main(void) {
    S s = {7, 8};
    struct P p = {&s, {{1, 2}, {3, 4}}};
    if (p.arr[1].b != 4) return 1;            /* array member: 4 */
    struct I2c c = {{1, 2}, 3};
    if (c.in.b != 2) return 2;                /* `struct I2 {...} in`: 2 */
    S4 d = {{1, 2}, 3};
    if (d.in.b != 2) return 3;                /* the issue's S4: 2 */
    S2 v = {{1, 2}, 3};
    S t = v.in;
    if (t.b != 2) return 4;                   /* initialize from the member: 2 */
    S u;
    u = v.in;
    if (u.b != 2) return 5;                   /* assign from the member: 2 */
    if (sizeof(v.in) != 8) return 6;          /* sizeof the member: 8 */
    S *q = &v.in;
    if (q->b != 2) return 7;                  /* &member into an S *: 2 */
    return 0;
}
