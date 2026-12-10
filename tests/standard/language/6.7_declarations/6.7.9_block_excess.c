/* 6.7.9_block_excess.c — LANG-6.7.9-11 (#216).
 * Verify=compile-fail, one test per ROW (-DROW=n). 6.7.9p2: no initializer
 * shall provide a value for an object not contained in the entity being
 * initialized. Rows 1-6 are block scope, each passing only on the error at the
 * excess value's line and column; before #216 they compiled with no
 * diagnostic (rows 1-3 then read 2, not 1; row 5 trapped at run time). Row 7
 * is the same union at file scope, reported once (by the file-scope check). */
union W { int a; long b; };
struct T { int a, b; };
struct T3 { int a, b, c; };
struct N { union W w; int z; };
#if ROW == 1
int main(void) { union W v = { 1, 2 }; return v.a; }                 /* union, a second value */
#elif ROW == 2
int main(void) { union W v = { .a = 1, 2 }; return v.a; }            /* union, after a designator */
#elif ROW == 3
int main(void) { struct N n = { { 1, 2 }, 3 }; return n.w.a; }       /* union inside a struct */
#elif ROW == 4
int main(void) { struct T t = { 1, 2, 3 }; return t.a; }             /* struct */
#elif ROW == 5
int main(void) { int a[2] = { 1, 2, 3 }; return a[0]; }              /* array */
#elif ROW == 6
int main(void) { struct T3 t = { .c = 1, 2 }; return t.a; }          /* struct, after the last member */
#elif ROW == 7
static union W g = { 1, 2 };                                         /* file scope */
int main(void) { return g.a; }
#else
#error "select a row with -DROW=1..7"
#endif
