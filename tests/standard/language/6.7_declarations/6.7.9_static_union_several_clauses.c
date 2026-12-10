/* 6.7.9_static_union_several_clauses.c — LANG-6.7.9-11 (#200). Verify=exit.
 * 6.7.9p17-p19: a union initializer may have several clauses; each
 * initializes the union in turn, a later one overriding an earlier one, and
 * after a designator chain such as `.in.x` a value continues inside that
 * member. R1-R3 were rejected at file scope before #200 ("too many
 * initializers for union"); R4-R5 already worked. Each row is checked at
 * file scope and, as a control, at block scope. */
struct In { int x, y; };
union U { int a; struct In in; };
union W { int a; long b; };
union S { struct In in; int a; };

static union U f1 = { .in.x = 1, 2 };       /* R1 chain, then a value inside it */
static union W f2 = { .a = 1, .b = 5 };     /* R2 the later member decides */
static union W f3 = { .b = 5, .a = 1 };     /* R3 the same, the other way round */
static union U f4 = { .in = { 1, 2 } };     /* R4 one designated clause */
static union S f5 = { { 1, 2 } };           /* R5 the first member, braced */

int main(void) {
    union U b1 = { .in.x = 1, 2 };
    union W b2 = { .a = 1, .b = 5 };
    union W b3 = { .b = 5, .a = 1 };
    union U b4 = { .in = { 1, 2 } };
    union S b5 = { { 1, 2 } };
    if (f1.in.x != 1 || f1.in.y != 2 || b1.in.x != 1 || b1.in.y != 2) return 1;  /* R1 */
    if (f2.b != 5 || b2.b != 5) return 2;                                       /* R2 */
    if (f3.a != 1 || b3.a != 1) return 3;                                       /* R3 */
    if (f4.in.x != 1 || f4.in.y != 2 || b4.in.x != 1 || b4.in.y != 2) return 4;  /* R4 */
    if (f5.in.x != 1 || f5.in.y != 2 || b5.in.x != 1 || b5.in.y != 2) return 5;  /* R5 */
    return 0;
}
