/* 6.7.9_block_static_member_constant_controls.c — LANG-6.7.9-04 (#273).
 * Verify=exit 0. Controls for 6.7.9_block_static_member_nonconstant.c:
 * block-scope statics initialized from the address of a member (also in a
 * chain and as aggregate elements) and from `sizeof` of a member stay
 * accepted, with host cc's values. Each check returns its own code. */
struct P { int m; int arr[2]; } gs = { 1, { 2, 3 } };
struct N { int k; struct P in; } gn = { 4, { 5, { 6, 7 } } };
int main(void) {
    static int *c1 = &gn.in.m;
    static int c2 = sizeof gs.m + sizeof gn.in.arr;
    static int *c3[2] = { &gs.m, &gn.in.m };
    static int c4 = sizeof(gs.m + 1);
    if (*c1 != 5) return 1;
    if (c2 != (int)(sizeof(int) * 3)) return 2;
    if (*c3[0] != 1 || *c3[1] != 5) return 3;
    if (c4 != (int)sizeof(int)) return 4;
    return 0;
}
