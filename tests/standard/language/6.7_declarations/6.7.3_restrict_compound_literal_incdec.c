/* 6.7.3_restrict_compound_literal_incdec.c — LANG-6.7.3-02 (#261).
 * Verify=compile-fail. 6.7.3p2: a restrict-qualified pointer to a function
 * type is diagnosed in the type name of a compound literal also when the
 * literal is the operand of prefix ++ (row 1); row 2 is the same literal not
 * under ++. Compiled with -DROW=n, each row is reported once at host cc's
 * line and column. The literal's type is a pointer to an object (the
 * restrict pointer), so ++ itself is valid (6.5.3.1p1). */
#if ROW == 1
int f(void) { return ++(int (* restrict *)(int)){ 0 } != 0; }
#elif ROW == 2
int f(void) { return (int (* restrict *)(int)){ 0 } != 0; }
#endif
