/* 6.5.16_assign_to_non_lvalue_controls.c — LANG-6.5.16-02 (#290) controls.
 * Verify=exit 0. Left operands that are lvalues are still assigned, simple and
 * compound, including ones whose subexpression is an rvalue such as `p + 1`.
 * Each check returns its own code. */
struct S { int m; };
int main(void)
{
    int a[3] = {0};
    int *p = a;
    struct S s = {0};
    struct S *ps = &s;
    int x = 0;
    *(p + 1) = 11;
    a[2] = 12;
    s.m = 13;
    ps->m += 4;
    (x) = 15;
    *p = 16;
    p[0] += 1;
    (p + 1)[1] -= 2;
    if (a[1] != 11) return 1;
    if (a[2] != 10) return 2;
    if (s.m != 17) return 3;
    if (x != 15) return 4;
    if (a[0] != 17) return 5;
    return 0;
}
