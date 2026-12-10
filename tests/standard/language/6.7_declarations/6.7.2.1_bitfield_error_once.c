/* 6.7.2.1_bitfield_error_once.c — LANG-6.7.2.1-05 (#252).
 * Verify=compile-fail, one test per ROW (-DROW=n); each row is one error.
 * A bit-field constraint violation in a struct or union body (6.7.2.1p4,
 * and the type of row 10, 6.7.2.1p5) is reported once, however many
 * declarations name the type, at file scope and at block scope. The error
 * is at host cc's position: a named bit-field's name, an unnamed one's type
 * specifier, and the width when it is not an integer constant expression.
 * Before #252 every row reported its error once per declaration naming the
 * type (three times), and all rows but 11 at the width. */
int n = 3;
#if ROW == 1
struct B { int f : 40; }; struct B x; struct B y;           /* issue #252 */
#elif ROW == 2
void g(void) { struct B { int f : 40; }; struct B x; struct B y; }
#elif ROW == 3
struct B { int f : 40; };
void g(void) { struct B x; struct B y; }
#elif ROW == 4
struct B { int f : 40; } x, y, z;                           /* one declaration */
#elif ROW == 5
union U { int f : 40; int i; }; union U x; union U y;       /* union */
#elif ROW == 6
struct O { struct { int f : 40; } i; }; struct O x; struct O y;   /* nested */
#elif ROW == 7
struct B { int f : 40; }; struct B *p; struct B h(void);
#elif ROW == 8
struct B { int f : -1; }; struct B x; struct B y;           /* negative */
#elif ROW == 9
struct B { int f : 0; }; struct B x; struct B y;            /* named, zero */
#elif ROW == 10
struct B { double f : 3; }; struct B x; struct B y;         /* 6.7.2.1p5 */
#elif ROW == 11
struct B { int f : n; }; struct B x; struct B y;            /* not an ICE */
#elif ROW == 12
struct B { int : 40; int g; }; struct B x; struct B y;      /* unnamed */
#elif ROW == 13
void g(void) { struct B { int f : -1; }; struct B x; struct B y; }
#else
#error "select a row with -DROW=1..13"
#endif
int main(void) { return 0; }
