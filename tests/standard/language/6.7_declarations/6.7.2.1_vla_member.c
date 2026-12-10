/* 6.7.2.1_vla_member.c — LANG-6.7.2.1-15 (#281).
 * Verify=compile-fail, one test per ROW (-DROW=n). A member of a structure
 * or union shall not have a variably modified type (6.7.2.1p9): member
 * names are not ordinary identifiers (footnote 125), so 6.7.6.2p2 is
 * violated, at file scope and at block scope. The error is at the member's
 * name, once per declarator; positions are host cc's (-pedantic-errors).
 * Before #281 every row compiled without a diagnostic. */
int n = 4;
const int cn = 4;
#if ROW == 1
struct S { char m[n]; };                            /* issue #281 */
#elif ROW == 2
union U { char m[n]; int i; };                      /* union */
#elif ROW == 3
struct O { struct I { char m[n]; } i; };            /* nested definition */
#elif ROW == 4
struct S { int a; char m[2][n]; };                  /* inner bound */
#elif ROW == 5
struct S { char (*p)[n]; };                         /* pointer to VLA */
#elif ROW == 6
struct S { char m[n + 1]; };                        /* expression bound */
#elif ROW == 7
void f(void) { struct S { char m[n]; } s; (void)s; }    /* block scope */
#elif ROW == 8
void f(int k) { struct S { char m[k]; }; }          /* block scope, parameter */
#elif ROW == 9
struct S { char a[n], b[n]; };                      /* two declarators */
#elif ROW == 10
struct S { char m[n]; } gs;                         /* with an object */
#elif ROW == 11
struct S { char m[cn]; };                           /* const int is not an ICE */
#else
#error "select a row with -DROW=1..11"
#endif
int main(void) { return 0; }
