/* 6.5.2.5_compound_literal_operand_constraints.c — LANG-6.5.2.5-05 (#240).
 * Verify=compile-fail, one test per ROW (-DROW=n). A compound literal is an
 * expression of its type (6.5.2.5p4), so the constraints of the operator it
 * is an operand of apply to it: initializing or assigning a scalar from a
 * struct (6.7.9p11, 6.5.16.1p1), a cast of a struct to a scalar (6.5.4p2),
 * `+` on a struct (6.5.6p2), assignment to a const-qualified one (6.5.16p2).
 * Its span starts at its `(`, so a diagnostic about the operand is there (rows
 * 2 and 6), as host cc reports it. */
struct T { int a; };
void g(int x);
int main(void) {
    int *q = 0;
    (void)q;
#if ROW == 1
    int *p = (struct T){1};
#elif ROW == 2
    return (int)(struct T){1};
#elif ROW == 3
    return 1 + (struct{int a;}){1};
#elif ROW == 4
    (const int){1} = 2;
#elif ROW == 5
    q = (struct T){1};
#elif ROW == 6
    g((struct T){1});
#else
#error "select a row with -DROW=1..6"
#endif
    return 0;
}
