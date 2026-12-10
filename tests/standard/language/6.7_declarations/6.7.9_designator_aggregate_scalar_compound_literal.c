/* 6.7.9_designator_aggregate_scalar_compound_literal.c — LANG-6.7.9-11 (#207). Verify=exit.
 * 6.7.9p17, p20: a designator naming an aggregate member, followed by
 * non-braced values, fills that member's subobjects in order and then
 * continues after it. Block scope. Before #207 wvmcc did not terminate. */
struct In { int x, y; };
struct N { struct In in; int z; };

int main(void) {
    struct N v = (struct N){ .in = 1, 2, 3 };
    return (v.in.x == 1 && v.in.y == 2 && v.z == 3) ? 0 : 1;
}
