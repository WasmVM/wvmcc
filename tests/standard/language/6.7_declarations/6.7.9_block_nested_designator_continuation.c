/* 6.7.9_block_nested_designator_continuation.c — LANG-6.7.9-11 (#182). Verify=exit.
 * 6.7.9p17: after a designator, initialization continues in order with the
 * subobject that follows the designated one; with a nested designator
 * (6.7.9p18) that is the next subobject inside the same member or element,
 * not the next top-level one. Block-scope initializers. */
struct In { int x, y; };
struct Out { struct In in; int z; };
struct Arr { int a[2]; int z; };

int main(void) {
    struct Out b = { .in.x = 1, 2 };     /* 2 -> b.in.y */
    struct Arr c = { .a[0] = 1, 2 };     /* 2 -> c.a[1] */
    int m[2][2] = { [0][0] = 1, 2 };     /* 2 -> m[0][1] */
    struct Out d = { .in.x = 1, 2, 3 };  /* in.y exhausted: 3 -> d.z */

    if (b.in.x != 1 || b.in.y != 2 || b.z != 0) return 1;
    if (c.a[0] != 1 || c.a[1] != 2 || c.z != 0) return 2;
    if (m[0][0] != 1 || m[0][1] != 2 || m[1][0] != 0 || m[1][1] != 0) return 3;
    if (d.in.x != 1 || d.in.y != 2 || d.z != 3) return 4;
    return 0;
}
