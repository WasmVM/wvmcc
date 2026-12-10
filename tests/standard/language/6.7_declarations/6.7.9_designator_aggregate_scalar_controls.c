/* 6.7.9_designator_aggregate_scalar_controls.c — LANG-6.7.9-11 (#207).
 * Verify=exit. Forms next to the #207 ones that already compiled correctly
 * before it: a braced member value, no designator, a nested designator, and a
 * function-local static (rewritten before code generation). */
struct In { int x, y; };
struct N { struct In in; int z; };

int main(void) {
    struct N a = { .in = {1, 2}, 3 };
    struct N b = { 1, 2, 3 };
    struct N c = { .in.x = 1, 2, 3 };
    static struct N d = { .in = 1, 2, 3 };
    if (a.in.x != 1 || a.in.y != 2 || a.z != 3) return 1;
    if (b.in.x != 1 || b.in.y != 2 || b.z != 3) return 2;
    if (c.in.x != 1 || c.in.y != 2 || c.z != 3) return 3;
    if (d.in.x != 1 || d.in.y != 2 || d.z != 3) return 4;
    return 0;
}
