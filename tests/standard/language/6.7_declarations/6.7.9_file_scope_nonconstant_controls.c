/* 6.7.9_file_scope_nonconstant_controls.c — LANG-6.7.9-04 (#270).
 * Verify=exit. Controls for 6.7.9_file_scope_nonconstant.c: constant
 * file-scope initializers (6.6p7-p9) stay accepted and give their values. */
int gv = 7;
int *gp;
int ga[4] = { 1, 2, 3, 4 };
struct S { int a; int b; } gs = { 5, 6 };
int c1 = 1 + 2;
int *c2 = &gv;
int *c3 = ga + 1;
int c4 = sizeof gv;
int *c5 = &ga[1];
int *c6 = &gs.b;
int c7[2] = { 1, 2 };
struct S c8 = { 1, 2 };
int c9 = 1 ? 2 : 3;
int *c10 = (int *)0;
const char *c11 = "s";
int main(void) {
    if (c1 != 3 || c2 != &gv || c3 != &ga[1] || c4 != (int)sizeof(int)) return 1;
    if (c5 != &ga[1] || c6 != &gs.b || c7[1] != 2 || c8.b != 2) return 2;
    if (c9 != 2 || c10 != 0 || c11[0] != 's') return 3;
    return 0;
}
