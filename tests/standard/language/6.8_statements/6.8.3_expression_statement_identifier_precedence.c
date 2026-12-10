/* 6.8.3_expression_statement_identifier_precedence.c — #185. Verify=exit.
 * 6.8.3 / 6.5: an expression statement is parsed like any other expression,
 * with the precedence and associativity of 6.5, also when it starts with an
 * identifier (the parser first looks at that identifier for a label, 6.8.1). */
static int calls;
static int f(void) { calls = 1; return 1; }
static int g(void) { calls = 2; return 1; }

/* 6.5.9 binds tighter than 6.5.15: (x == 0) ? f() : g(). */
static int eq_cond(int x) { calls = 0; x == 0 ? f() : g(); return calls; }
/* 6.5.6 and 6.5.9 bind tighter than 6.5.15: ((x + 1) == 2) ? f() : g(). */
static int add_eq_cond(int x) { calls = 0; x + 1 == 2 ? f() : g(); return calls; }
/* A conditional whose first operand is the identifier itself. */
static int bare_cond(int x) { calls = 0; x ? f() : g(); return calls; }
/* 6.5.6 is left-associative: (x - 2) - 1 is 0 for x == 3, so the && does not
 * evaluate f(); grouped as x - (2 - 1) it would be 2 and f() would run. */
static int left_assoc(int x) { calls = 0; x - 2 - 1 && f(); return calls; }

int main(void) {
    if (eq_cond(0) != 1) return 1;
    if (eq_cond(5) != 2) return 2;
    if (add_eq_cond(1) != 1) return 3;
    if (bare_cond(1) != 1) return 4;
    if (bare_cond(0) != 2) return 5;
    if (left_assoc(3) != 0) return 6;
    if (left_assoc(4) != 1) return 7;
    return 0;
}
