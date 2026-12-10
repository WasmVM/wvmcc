/* 6.7.9_file_scope_compound_literal_controls.c — LANG-6.7.9-04 (#279).
 * Verify=exit 0. Controls for 6.7.9_file_scope_compound_literal_value.c: the
 * address of a file-scope compound literal (6.5.2.5p5, 6.6p9) and an array
 * one, which decays to an address constant (6.3.2.1p3), still initialize
 * static objects, and so does a plain constant. p6 is an array one whose
 * type-name has a parenthesized abstract declarator. Each check returns its
 * own code. */
typedef int A[2];
static int y = 42;
static int *p1 = &(int){42};
static int *p2 = (int[]){1, 2};
static int *p3 = (A){3, 4};
static const int *p4 = (const int[]){5};
static double *p5 = &(double){1.5};
static int inc(int x) { return x + 1; }
static int (**p6)(int) = (int (*[1])(int)){ inc };

int main(void) {
    if (y != 42) return 1;
    if (*p1 != 42) return 2;
    if (p2[0] != 1 || p2[1] != 2) return 3;
    if (p3[1] != 4) return 4;
    if (*p4 != 5) return 5;
    if (*p5 != 1.5) return 6;
    if (p6[0](1) != 2) return 7;
    return 0;
}
