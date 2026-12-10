/* 6.7.9_designator_aggregate_scalar_file_scope.c — LANG-6.7.9-11 (#207).
 * Verify=exit. The #207 form at file scope: a designator naming an aggregate
 * member followed by non-braced values fills that member and continues after
 * it (6.7.9p17, p20). Host cc (Apple clang, -std=c17): 1 2 3. Rejected
 * before #194 ("invalid initializer for struct/union"). */
struct In { int x, y; };
struct N { struct In in; int z; };

static struct N v = { .in = 1, 2, 3 };

int main(void) {
    if (v.in.x != 1 || v.in.y != 2 || v.z != 3) return 1;
    return 0;
}
