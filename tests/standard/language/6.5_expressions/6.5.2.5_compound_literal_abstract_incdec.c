/* 6.5.2.5_compound_literal_abstract_incdec.c — LANG-6.5.2.5-01 (#261).
 * Verify=run, exit 0. A compound literal whose type name has an abstract
 * declarator, or begins with a type qualifier, is a postfix-expression also
 * as the operand of prefix ++/-- (6.5.2.5p3, 6.5.3.1): an element of an
 * array or pointer compound literal, with ++ and --, and a volatile-first
 * type name with and without a declarator. Each row returns its own code;
 * the expected values are host cc's. Before #261 rows T1-T6 did not compile
 * ("expected ')' after type name" / "expected ')'"); K1-K7 are controls. K7 is an
 * enum type name under ++, which is correct before #261 too. */
enum E { A = 4, B };

int main(void) {
    int x2 = 7, x4 = 7, xk = 7;
    if (++(int[3]){ 1, 2, 3 }[1] != 3) return 1;               /* T1 array, ++ */
    if (++(int *){ &x2 }[0] != 8 || x2 != 8) return 2;         /* T2 pointer, ++ */
    if (--(int[3]){ 1, 2, 3 }[2] != 2) return 3;               /* T3 array, -- */
    if (--(int *){ &x4 }[0] != 6 || x4 != 6) return 4;         /* T4 pointer, -- */
    if (++(volatile int[3]){ 1, 2, 3 }[1] != 3) return 5;      /* T5 qualifier first, declarator */
    if (++(volatile int){ 5 } != 6) return 6;                  /* T6 qualifier first, no declarator */
    if ((int[3]){ 1, 2, 3 }[1] + 1 != 3) return 7;             /* K1 not under ++ */
    if ((int *){ &xk }[0] + 1 != 8) return 8;                  /* K2 not under ++, pointer */
    if ((int[3]){ 1, 2, 3 }[1]++ != 2) return 9;               /* K3 postfix ++ */
    if ((volatile int[3]){ 1, 2, 3 }[1] + 1 != 3) return 10;   /* K4 qualifier first, not under ++ */
    if (++(int){ 5 } != 6) return 11;                          /* K5 no declarator, no qualifier */
    if (++(enum E){ A } != 5) return 12;                       /* K7 enum, no declarator */
    return 0;
}
