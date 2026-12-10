/* 6.5.3.3_unary_operand_type_controls.c — LANG-6.5.3.3-05 (#211). Verify=exit.
 * The operands 6.5.3.3p1 allows stay accepted and keep their values: + and -
 * on integer and floating operands, ~ on an integer, ! on a pointer and on a
 * floating value. */
int main(void) {
    int i = 5, x = 0;
    int *p = &x, *q = 0;
    double d = 2.5;
    if (-i != -5 || +i != 5) return 1;
    if ((int)-d != -2 || (int)+d != 2) return 2;
    if (~i != -6) return 3;
    if (!p != 0 || !q != 1) return 4;
    if (!d != 0 || !(d - 2.5) != 1) return 5;
    return 0;
}
