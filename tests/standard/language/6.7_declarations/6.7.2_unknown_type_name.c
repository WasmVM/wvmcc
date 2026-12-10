/* LANG-6.7.2-02 (#175) — 6.7.2p2 (constraint): each declaration has at least
 * one type specifier, and a typedef name must have been declared (6.7.8). An
 * undeclared identifier used as a type name is rejected at the identifier,
 * where host cc reports "unknown type name": at file scope, in a typedef (file
 * and block scope), as a struct member and as a parameter. One row per -DROW=n. */
#if ROW == 1
typedef undeclared_t alias_t;
#elif ROW == 2
undeclared_t *p;
#elif ROW == 3
undeclared_t q;
#elif ROW == 4
int f(void) { typedef undeclared_t alias_t; return 0; }
#elif ROW == 5
static undeclared_t *sp;
#elif ROW == 6
struct S { undeclared_t m; int k; };
#elif ROW == 7
void g(undeclared_t x);
#elif ROW == 8
typedef undeclared_t alias_t;
alias_t v;
#endif
