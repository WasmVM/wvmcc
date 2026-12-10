/* 6.5.2.5_compound_literal_operand_controls.c — LANG-6.5.2.5-05 (#240).
 * Verify=exit 0. Valid uses of compound literals next to the constraints the
 * compile-fail file checks: a struct from a struct, a scalar from a scalar,
 * an array converted to a pointer, a cast to void and between scalars,
 * arithmetic on a scalar and on a member, assignment to a non-const one, a
 * struct argument, and reading a const one. Each group returns its own code. */
struct T { int a; };
static int take(struct T t) { return t.a; }
int main(void) {
    struct T s = (struct T){ 1 };
    s = (struct T){ 2 };
    if (s.a != 2) return 1;
    int x = (int){ 3 };
    if (x != 3) return 2;
    int *p = (int[]){ 4, 5 };
    if (p[1] != 5 || *((int[]){ 6, 7 } + 1) != 7) return 3;
    (void)(struct T){ 8 };
    if ((int)(double){ 9.5 } != 9) return 4;
    if (1 + (int){ 2 } != 3 || (struct T){ 10 }.a + 1 != 11) return 5;
    (int){ 0 } = 12;
    if (take((struct T){ 13 }) != 13) return 6;
    const int *cp = &(const int){ 14 };
    if (*cp != 14 || (const int){ 15 } + 1 != 16) return 7;
    return 0;
}
