/* 6.7.9_file_scope_nonconstant.c — LANG-6.7.9-04 (#270).
 * Verify=compile-fail, one test per ROW (-DROW=n); each row is one error.
 * Every expression in the initializer of an object with static or thread
 * storage duration is a constant expression (6.7.9p4, 6.6p7-p9). A file-scope
 * initializer that is not is reported at the subexpression host cc reports:
 * a binary operation at its operator, a member value at the member name, a
 * type-changing cast at its `(` (a cast to the operand's own type at the
 * operand), a parenthesized operand inside the parentheses, and an operand,
 * a call, an element, `*`, a unary operator or `?:` at its start. A braced
 * list is reported at its first such element, once.
 * Row 10, `(1, 2)`, uses the comma operator (6.6p3) and keeps the
 * declarator position and its own message.
 * Controls: 6.7.9_file_scope_nonconstant_controls.c and
 * 6.7.9_file_scope_nonconstant_accepted.c. */
int gv;
int *gp;
int ga[4];
struct S { int a; int b; } gs;
int f(void);
#if ROW == 1
int fa[2] = { gv, 1 };
#elif ROW == 2
int x = gv;
#elif ROW == 3
int x = gv + 1;
#elif ROW == 4
int x = 1 + gv * 2;
#elif ROW == 5
int x = gv && 1;
#elif ROW == 6
int x = gv = 1;
#elif ROW == 7
int x = -gv;
#elif ROW == 8
int x = *gp;
#elif ROW == 9
long x = (long)gv;
#elif ROW == 10
int y = (1, 2);
#elif ROW == 11
int x = (int)gv;
#elif ROW == 12
int x = f();
#elif ROW == 13
int x = ga[1];
#elif ROW == 14
int x = gs.b;
#elif ROW == 15
int x = (gv);
#elif ROW == 16
int x = gv ? 1 : 2;
#elif ROW == 17
int x = 0 ? 2 : gv;
#elif ROW == 18
int fb[3] = { gv, gv, 1 };
#elif ROW == 19
struct S s = { 1, gv };
#elif ROW == 20
int d[3] = { [2] = gv };
#elif ROW == 22
static int x = gv;
#else
#error "select a row with -DROW=1..20 or 22"
#endif
