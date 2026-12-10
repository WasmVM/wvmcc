/* LANG-6.5.3-01 (#212) — a diagnostic on a unary-operator expression points
 * at its operator (6.5.3), and on a cast at its `(` (6.5.4), not at the
 * operand. One test per ROW (-DROW=n); each passes only on the expected
 * line:column (tests/standard/CMakeLists.txt). */
#if ROW == 1
int a[ - 1];
#elif ROW == 2
int b[(-1)];
#elif ROW == 3
int c[(int)-1];
#else
#error "select a row with -DROW=1..3"
#endif
