/* 6.5.3.4_sizeof_compound_literal.c — LANG-6.5.3.4-01 (#234). Verify=run,
 * exit 0. A compound literal `( type-name ) { initializer-list }` is a
 * postfix-expression (6.5.2.5p1), so `sizeof (T){ ... }` without extra
 * parentheses is `sizeof unary-expression` (6.5.3): its value is the size of
 * the literal's type, the operand is not evaluated (6.5.3.4p2), and at file
 * scope it is an integer constant expression (6.6p6, 6.7.9p4). Scalar,
 * array and struct literals, with and without designators. Each row returns
 * its own code; the expected values are host cc's. Before #234 rows T1-T10
 * did not compile, except T9, which compiled and ran the literal's `i++`.
 * K1-K13 are controls. */
static unsigned long t8 = sizeof (int[]){ 1, 2 };      /* T8 file scope */
static unsigned long k7 = sizeof ((int[]){ 1, 2 });    /* K7 file scope, parenthesized */
static unsigned long k12 = sizeof (int);               /* K12 file scope, type name */

int main(void) {
    int i = 0, j = 0, x = 0, y = 7;
    if (!(sizeof (int){ 1 } == 4)) return 1;                               /* T1 scalar */
    if (sizeof (int[]){ [5] = 1 } != 24) return 2;                         /* T2 array, designator */
    if (sizeof (int[]){ 1, 2, 3 } != 12) return 3;                         /* T3 array */
    if (!(sizeof (int[]){ 1, 2 } == 8)) return 4;                          /* T4 array, compared */
    if ((int)sizeof (int[]){ 1, 2, 3 } != 12) return 5;                    /* T5 under a cast */
    if (!(sizeof (struct { int a, b; }){ 1, 2 } == 8)) return 6;           /* T6 struct */
    if (!(sizeof (struct { int a, b; }){ .b = 2 } == 8)) return 7;         /* T7 struct, designator */
    if (t8 != 8) return 8;                                                 /* T8 */
    (void)sizeof (int){ i++ };
    if (i != 0) return 9;                                                  /* T9 not evaluated */
    if (!(sizeof (int[]){ 1, 2, 3 }[0] == 4)) return 10;                   /* T10 postfix suffix */
    if ((int)sizeof (int) + 1 != 5) return 21;                             /* K1 sizeof (T) then + */
    if ((int)sizeof x != 4) return 22;                                     /* K2 sizeof x */
    if ((int)sizeof ((int[]){ 1, 2, 3 }) != 12) return 23;                 /* K3 parenthesized array */
    if ((int)sizeof ((int){ 1 }) != 4) return 24;                          /* K4 parenthesized scalar */
    if ((int)sizeof ((int[]){ [5] = 1 }) != 24) return 25;                 /* K5 parenthesized designator */
    if (sizeof ((struct { int a, b; }){ 1, 2 }) != 8
        || sizeof ((struct { int a, b; }){ .b = 2 }) != 8) return 26;      /* K6 parenthesized struct */
    if (k7 != 8) return 27;                                                /* K7 */
    if ((int)sizeof (int[3]) != 12) return 28;                             /* K8 sizeof (T[N]) */
    if ((int)sizeof (int * const) != 8) return 29;                         /* K9 * const */
    (void)sizeof ((int){ j++ });
    if (j != 0) return 30;                                                 /* K10 parenthesized, not evaluated */
    if ((int)sizeof ((int[]){ 1, 2, 3 }[0]) != 4) return 31;               /* K11 parenthesized, postfix */
    if (k12 != 4) return 32;                                               /* K12 */
    if (-(int){ -1 } + !(int){ 0 } + ~(int){ -2 } + +(int){ 1 }
        + *(int *){ &y } + *&(int){ 3 } + (long)(int){ 4 } != 18) return 33; /* K13 other unary operators, cast */
    return 0;
}
