/* 6.7.9_scalar_empty_braces.c — LANG-6.7.9-16 (#287).
 * Verify=compile-fail, one test per ROW (-DROW=n). 6.7.9p1: an
 * initializer-list has at least one initializer, so `{}` is a syntax
 * violation before C23 and needs a diagnostic (5.1.1.3p1). wvmcc reports it
 * for a declared scalar at the `{`. Each row passes only on that one error and
 * fails on a second error or on the "cannot be encoded" warning; before #287
 * every row compiled (rows 4 and 5 with that warning only). */
#if ROW == 1
int f(void) { int v = {}; return v; }                         /* automatic */
#elif ROW == 2
int f(void) { int v = {}; int *p = &v; return *p; }           /* automatic, address taken */
#elif ROW == 3
int f(void) { static int v = {}; return v; }                  /* block static */
#elif ROW == 4
int v = {};                                                    /* file scope */
int f(void) { return v; }
#elif ROW == 5
int *v = {};                                                   /* file scope, pointer */
int f(void) { return v != 0; }
#else
#error "select a row with -DROW=1..5"
#endif
int main(void) { return f(); }
