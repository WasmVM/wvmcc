/* 6.3.2.1_array_decay_scalar_contexts.c — LANG-6.3.2.1-03 (#319). Verify=exit.
 * An array operand (a string literal or a named array) is converted to a
 * pointer (6.3.2.1p3), which is scalar, so it is accepted where a scalar is
 * required: the controlling expression of if/while/do/for (6.8.4.1p1,
 * 6.8.5p2), the operands of && and || (6.5.13p2, 6.5.14p2) and the first
 * operand of ?: (6.5.15p2). The pointer is never null, so each compares true. */
int main(void) {
    int a[2] = {0, 0};
    int x = 0, n;

    if ("s") x = 1; else return 1;
    if (a) x = 2; else return 2;
    if (x != 2) return 3;

    n = 0;
    while ("s") { if (++n == 3) break; }
    if (n != 3) return 4;

    n = 0;
    for (; a; ) { if (++n == 2) break; }
    if (n != 2) return 5;

    n = 0;
    do { if (++n == 4) break; } while ("s");
    if (n != 4) return 6;

    x = 0;
    if (("s" && x) != 0 || (a && 1) != 1) return 7;
    if ((x || "s") != 1 || (a || x) != 1) return 8;
    if (("s" ? 10 : 20) != 10 || (a ? 10 : 20) != 10) return 9;
    return 0;
}
