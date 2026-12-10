/* 6.5.16_assign_to_non_lvalue.c — LANG-6.5.16-02 (#290). Verify=compile-fail,
 * one test per ROW (-DROW=n). An assignment's left operand shall be a
 * modifiable lvalue (6.5.16p2). One that is an rvalue by its kind is an error
 * at the assignment operator, in host cc's words; host cc's line and column,
 * except row 10 (a cast; host cc is at its `(`). Before #290 rows 1-6 compiled
 * with no diagnostic and rows 7-10 ended in "module validation failed" at
 * 0:0. */
int f(void);
#if ROW == 1
int main(void) { int a[3]; int *p = a; (p + 1) = 0; return 0; }      /* pointer + n */
#elif ROW == 2
int main(void) { int la[3]; (la + 1) = 0; return 0; }                /* array + n */
#elif ROW == 3
int main(void) { int a[3]; int *p = a; (p + 1) += 1; return 0; }     /* compound */
#elif ROW == 4
int main(void) { int la[3]; (la + 1) += 1; return 0; }               /* compound, array */
#elif ROW == 5
int main(void) { f() = 0; return 0; }                                /* call */
#elif ROW == 6
int main(void) { int x = 0; (x, x) = 1; return x; }                  /* comma */
#elif ROW == 7
int main(void) { int x = 0; (x + 1) = 0; return x; }                 /* arithmetic */
#elif ROW == 8
int main(void) { int x = 0, y = 0; (x ? x : y) = 1; return x + y; }  /* conditional */
#elif ROW == 9
int main(void) { int x = 0; 1 = x; return x; }                       /* constant */
#elif ROW == 10
int main(void) { int x = 0; (int)x = 1; return x; }                  /* cast: at the `=`; host cc is at the `(` (Owner, 2026-11-05) */
#else
#error "select a row with -DROW=1..10"
#endif
