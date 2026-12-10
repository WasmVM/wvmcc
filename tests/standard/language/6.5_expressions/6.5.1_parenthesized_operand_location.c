/* 6.5.1_parenthesized_operand_location.c — LANG-6.5.1-03 (#219).
 * Verify=compile-fail, one test per ROW (-DROW=n). A parenthesized expression
 * is a primary expression (6.5.1p5); a diagnostic about the operand as a
 * whole is located at its outermost `(`, as host cc does: an array size
 * (6.7.6.2p1), a static assertion (6.7.10p2) and a call argument (6.5.2.2p2).
 * Before #219 these were at the first token inside the parentheses. Rows 8-9
 * are the same diagnostics without parentheses (unchanged). */
struct S { int a; };
int f(int);
int g(int, int);
#if ROW == 1
int b[(-1)];                                    /* array size, file scope */
#elif ROW == 2
int main(void) { int b[(-1)]; return 0; }       /* array size, block scope */
#elif ROW == 3
int c[((-2))];                                  /* nested parentheses */
#elif ROW == 4
_Static_assert((0), "m");                       /* static assertion, file scope */
#elif ROW == 5
int main(void) { _Static_assert((0), "m"); return 0; }   /* block scope */
#elif ROW == 6
int main(void) { struct S s = {0}; return f((s)); }      /* call argument */
#elif ROW == 7
int main(void) { struct S s = {0}; return g(1, ((s))); } /* second argument */
#elif ROW == 8
int a[ - 1];                                    /* control: no parentheses */
#elif ROW == 9
int main(void) { struct S s = {0}; return f(s); }        /* control */
#else
#error "select a row with -DROW=1..9"
#endif
