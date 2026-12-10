/* 6.8.5.3_for_clause1_scope.c — LANG-6.8.5.3-03 (#174 c). Verify=compile-fail.
 * 6.8.5p5: an identifier declared in clause-1 is in scope only for the for
 * statement, so naming the second declarator after the loop is an error. */
int main(void) {
    for (int i = 0, j = 5; i < 1; i++) ;
    return j;
}
