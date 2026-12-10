/* 6.7.9_scalar_nested_braces.c — LANG-6.7.9-01 (#287).
 * Verify=compile-fail, one test per ROW (-DROW=n). 6.7.9p11: the initializer
 * for a scalar is a single expression, optionally enclosed in braces; a second
 * pair of braces is undefined behaviour, which wvmcc rejects at every storage
 * class as it already did for a file-scope arithmetic object
 * (`invalid initializer for scalar` at the inner `{`, see
 * static-initializer-location-8). Each row passes only on that one error;
 * before #287 every row compiled with no diagnostic. */
int x = 1;
#if ROW == 1
int f(void) { int v = { { 1 } }; return v; }                  /* automatic */
#elif ROW == 2
int f(void) { int v = { { 1 } }; int *p = &v; return *p; }    /* automatic, address taken */
#elif ROW == 3
int f(void) { static int v = { { 1 } }; return v; }           /* block static */
#elif ROW == 4
int *v = { { &x } };                                           /* file scope, pointer */
int f(void) { return *v; }
#elif ROW == 5
int f(void) { int *v = { { &x } }; return *v; }               /* automatic pointer */
#else
#error "select a row with -DROW=1..5"
#endif
int main(void) { return f(); }
