/* 6.7.7_compound_literal_function_layer.c — LANG-6.7.7-01 (#289).
 * Verify=run, exit 0. A compound literal whose type name's parenthesized
 * abstract declarator has a function layer has the type its type name names
 * (6.5.2.5p3-p4, 6.7.7p2): `(int (*[2])(int)){…}` is an array of 2 pointers
 * to function, not one pointer, and its function layers have their parameter
 * types, as a declaration of the same type has (6.7.6.3). Each row returns
 * its own code; the expected values are host cc's.
 * Before #289: A1-A4 gave 8; U1, U3 and U4 trapped (unreachable); U2, V1 and
 * V2 were rejected ("called object is not a function or function pointer")
 * and P1 too ("indirect call: unable to determine callee type"). The
 * _Static_assert (A5, an integer constant expression, 6.6p6) failed, so
 * before #289 this whole file does not compile.
 * C1-C4 are compound literals without a function layer, P2 one whose
 * outermost layer is a pointer, and C5-C6 the sizeof(type-name) of #285:
 * controls. */
static int f(int x) { return x + 1; }
static int g(int x) { return x * 2; }
static int h(void) { return 7; }
static double d(double x) { return x / 2; }

int main(void) {
    _Static_assert(sizeof (int (*[2])(int)){ 0 } == 16, "A5");                 /* A5 */
    if (sizeof (int (*[2])(int)){ 0 } != 16) return 1;                           /* A1 array of function pointers */
    if (sizeof ((int (*[2])(int)){ 0 }) != 16) return 2;                         /* A2 the same, parenthesized */
    if (sizeof (int (*[3])(void)){ 0 } != 24) return 3;                          /* A3 array of function pointers */
    if (sizeof (int *(*[2])(int)){ 0 } != 16) return 4;                          /* A4 functions returning a pointer */
    int (**p)(int) = (int (*[2])(int)){ f, g };
    if (p[1](3) != 6) return 5;                                                  /* U1 call through the decayed literal */
    if ((int (*[2])(int)){ f, g }[1](3) != 6) return 6;                          /* U2 call through an element */
    if (!((int (*[2])(int)){ f, g }[0] == f && (int (*[2])(int)){ f, g }[1] == g)) return 7;   /* U3 element values */
    int (*q)(int) = (int (*[2])(int)){ f, g }[1];
    if (q(5) != 10) return 8;                                                    /* U4 an element as a value */
    if ((int (*[1])(void)){ h }[0]() != 7) return 9;                             /* V1 a (void) parameter list */
    if ((int)((double (*[1])(double)){ d }[0](9) * 2) != 9) return 10;           /* V2 the argument converted to double */
    if ((int (*)(int)){ f }(3) != 4) return 11;                                  /* P1 a pointer to function, called */
    int (*r)(int) = (int (*)(int)){ f };
    if (r(4) != 5) return 12;                                                    /* P2 a pointer to function, as a value */
    if (sizeof (int (*)(int)){ 0 } != 8) return 13;                              /* P3 its size */
    if (sizeof (int[3]){ 0 } != 12) return 14;                                   /* C1 array */
    if (sizeof (int (*[2])[3]){ 0 } != 16) return 15;                            /* C2 array of pointers to array */
    if (sizeof ((int[3]){ 0 }) != 12) return 16;                                 /* C3 array, parenthesized */
    if (sizeof (int *){ 0 } != 8) return 17;                                     /* C4 pointer */
    if (sizeof (int (*[2])(int)) != 16) return 18;                               /* C5 sizeof(type-name), #285 */
    if (sizeof (int (*[3])(void)) != 24) return 19;                              /* C6 sizeof(type-name), #285 */
    return 0;
}
