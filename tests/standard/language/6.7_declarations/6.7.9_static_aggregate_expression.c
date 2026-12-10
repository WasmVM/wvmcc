/* 6.7.9_static_aggregate_expression.c — LANG-6.7.9-04 (#248).
 * Verify=compile-fail, one test per ROW (-DROW=n). A struct or union object
 * with static or thread storage duration is initialized from constant
 * expressions (6.7.9p4), and an expression of struct or union type is never
 * one, so such an object takes a braced list. Rows 1-7 are block-scope
 * statics, rows 8-9 file-scope unions; each is reported at the declarator,
 * as the file-scope struct form is (#213). Before #248 rows 1-8 were
 * accepted and the object held a wrong value; row 9 was rejected only as
 * not a constant expression, which it still is. */
struct S { int a; double b; };
union U { int i; double d; };
typedef struct S TS;
static const struct S g = { 7, 8.5 };
static const union U gu = { 3 };
#if ROW == 1
int main(void) { static struct S v = (struct S){ 1, 2.5 }; return v.a; }
#elif ROW == 2
int main(void) { static struct S v = g; return v.a; }
#elif ROW == 3
int main(void) { static struct S v = 1 ? g : g; return v.a; }
#elif ROW == 4
int main(void) { static union U v = (union U){ 3 }; return v.i; }
#elif ROW == 5
int main(void) { static const struct S v = g; return v.a; }
#elif ROW == 6
int main(void) { static TS v = g; return v.a; }
#elif ROW == 7
int main(void) { static _Thread_local union U v = gu; return v.i; }
#elif ROW == 8
union U v = (union U){ 3 };
int main(void) { return v.i; }
#elif ROW == 9
static union U v = gu;
int main(void) { return v.i; }
#else
#error "select a row with -DROW=1..9"
#endif
