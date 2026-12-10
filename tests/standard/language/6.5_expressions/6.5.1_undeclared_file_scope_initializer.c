/* LANG-6.5.1-04 (#215) — 6.5.1p2: an identifier is a primary expression
 * only once declared. An undeclared name in a file-scope initializer is
 * rejected at its use, as host cc does; it used to compile to a null pointer.
 * One test per ROW (-DROW=n), checked at line:column (tests/standard/CMakeLists.txt). */
#if ROW == 1
static float (*const p)(float) = nosuchfn;
#elif ROW == 2
static int *q = &nosuchvar;
#elif ROW == 3
int *g = &nosuchvar;
#else
#error "select a row with -DROW=1..3"
#endif
int main(void) { return 0; }
