/* #173 (Owner 2026-10-26) — an enumeration constant declared in a block has
 * that block's scope (C17 6.2.1p4). Two blocks may declare enumerators of the
 * same name with different values, and each use sees its own. Before #173
 * wvmcc kept one value per name for the whole translation unit, so every
 * runtime use of B got the last one declared. Also guards that uses in scope
 * and file-scope enumeration constants behave as before. Host cc gives 0. */
int B_obj = 100;
enum { F = 4 };
static int f(void) { enum { B = 7 }; return B; }
static int g(void) { enum { B = 9 }; return B; }
int main(void) {
    int r = 0;
    { enum { B = 3 }; r += B; }                       /* 3 */
    { enum { B = 5 }; r += B * 10; }                  /* 50 */
    if (r != 53) return 1;
    switch (r) { default: { enum { K = 53 }; switch (r) { case K: r += 1; } } }
    if (r != 54) return 2;                            /* block enum as a case label */
    if (f() != 7 || g() != 9) return 3;
    { enum { C = 6 }; { int C = 1; r += C; } r += C; } /* a local hides it, then 6 */
    if (r != 61) return 4;
    if (F + B_obj != 104) return 5;                   /* file scope unchanged */
    return 0;
}
