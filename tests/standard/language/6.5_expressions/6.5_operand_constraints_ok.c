/* 6.5_operand_constraints_ok.c — controls for #239. Verify=run, exit 0.
 * Valid subscripts (either operand may be the pointer, 6.5.2.1p2),
 * dereferences of a pointer, an array and a function designator, and ++/--
 * on lvalues (a variable, a dereference, an element, a parenthesized
 * variable), with host cc's values. */
static int g(void) { return 7; }

int main(void)
{
    int a[3] = { 4, 5, 6 };
    int *p = a;
    int x = 1;
    if (a[1] != 5 || p[0] != 4 || 1[a] != 5 || 2[p] != 6) return 1;
    if (*p != 4 || *a != 4 || (*g)() != 7) return 2;
    x++; ++x; (x)++; (*p)++; a[1]--;
    if (x != 4 || a[0] != 5 || a[1] != 4) return 3;
    return 0;
}
