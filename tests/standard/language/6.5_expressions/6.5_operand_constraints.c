/* 6.5_operand_constraints.c — LANG-6.5.2.1-03, LANG-6.5.3.2-05,
 * LANG-6.5.2.4-02 (#239). Verify=compile-fail, one test per ROW (-DROW=n).
 * A subscript needs a pointer and an integer (6.5.2.1p1), unary `*` a pointer
 * (6.5.3.2p2), and ++/-- a modifiable lvalue (6.5.2.4p1, 6.5.3.1p1). Each is a
 * semantic error at host cc's line and column; before #239 rows 1-4 and 6-10
 * ended in "module validation failed" at 0:0, row 5 compiled with no
 * diagnostic and row 11 reported "use of undeclared identifier". */
struct S { int a; };
int f(void);
enum { E = 1 };
#if ROW == 1
int main(void) { int x = 1; return x[0]; }                  /* int subscripted */
#elif ROW == 2
int main(void) { int x = 1; return 0[x]; }                  /* index form */
#elif ROW == 3
int main(void) { double d = 1; return d[0]; }               /* double */
#elif ROW == 4
int main(void) { int x = 1; return *x; }                    /* * on an int */
#elif ROW == 5
int main(void) { struct S s = {0}; return s[0].a; }         /* struct subscripted */
#elif ROW == 6
int main(void) { int y = 3++; return y; }                   /* postfix on a constant */
#elif ROW == 7
int main(void) { int y = (3)++; return y; }                 /* parenthesized */
#elif ROW == 8
int main(void) { int y = ++3; return y; }                   /* prefix */
#elif ROW == 9
int main(void) { int x = 1; int y = (x + 1)++; return y; }  /* binary expression */
#elif ROW == 10
int main(void) { return f()++; }                            /* call */
#elif ROW == 11
int main(void) { return E++; }                              /* enumeration constant */
#else
#error "select a row with -DROW=1..11"
#endif
