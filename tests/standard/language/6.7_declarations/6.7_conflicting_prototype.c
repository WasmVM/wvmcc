/* 6.7_conflicting_prototype.c — LANG-6.7-04 (#193).
 * Verify=compile-fail, one test per ROW (-DROW=n). All declarations in the
 * same scope that refer to the same function shall specify compatible types
 * (6.7p4); two function types with parameter type lists are compatible only
 * if they agree in the number of parameters and the use of the ellipsis, and
 * corresponding parameters have compatible types (6.7.6.3p15). Each row
 * redeclares a function with the same number of parameters but an
 * incompatible type, and is reported once, at the later declarator's name, as
 * host cc reports it. Rows 1 and 2 are the issue's c1.c and c2.c; row 3 is
 * two declarations without a definition; row 4 adds an ellipsis. Before #193
 * every row was accepted with no diagnostic. */
#if ROW == 1
static int f(int);
static int f(double *a) { return a != 0; }
#elif ROW == 2
int g(int x);
int g(long x) { return (int)x; }
#elif ROW == 3
int k(int);
int k(double);
#elif ROW == 4
int e(int);
int e(int, ...);
#endif
int main(void) { return 0; }
