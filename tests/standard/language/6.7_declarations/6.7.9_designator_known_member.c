/* 6.7.9_designator_known_member.c — LANG-6.7.9-11 (#209). Verify=exit.
 * Controls for 6.7.9_designator_unknown_member.c: member designators that do
 * name a member, including one of an anonymous member and one of a union, stay
 * accepted at both scopes and give host cc's values. */
struct In { int x, y; };
struct N { struct In in; int z; };
struct E { int a; struct { int p, q; }; int z; };
union U { int a; long b; };

static struct N f1 = { .in.x = 1, .in.y = 2 };       /* R1 chain */
static struct N f2 = { .in = { .y = 4 }, .z = 5 };   /* R2 nested braces */
static struct E f3 = { .q = 6 };                     /* R3 member of an anonymous member */
static union U f4 = { .b = 7 };                      /* R4 union */

int main(void) {
    struct N b1 = { .in.x = 1, .in.y = 2 };
    struct N b2 = { .in = { .y = 4 }, .z = 5 };
    struct E b3 = { .q = 6 };
    union U b4 = { .b = 7 };
    if (f1.in.x != 1 || f1.in.y != 2 || f1.z != 0) return 1;
    if (f2.in.x != 0 || f2.in.y != 4 || f2.z != 5) return 2;
    if (f3.a != 0 || f3.p != 0 || f3.q != 6 || f3.z != 0) return 3;
    if (f4.b != 7) return 4;
    if (b1.in.x != 1 || b1.in.y != 2 || b1.z != 0) return 5;
    if (b2.in.x != 0 || b2.in.y != 4 || b2.z != 5) return 6;
    if (b3.a != 0 || b3.p != 0 || b3.q != 6 || b3.z != 0) return 7;
    if (b4.b != 7) return 8;
    return 0;
}
