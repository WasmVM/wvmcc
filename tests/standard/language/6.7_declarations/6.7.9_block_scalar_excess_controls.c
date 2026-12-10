/* 6.7.9_block_scalar_excess_controls.c — LANG-6.7.9-02 (#237). Verify=exit.
 * Controls for 6.7.9_block_scalar_excess.c: a block-scope scalar with one
 * value, braced or not (6.7.9p11), stays accepted, automatic and static;
 * two values for an array or struct, qualified or not, are not excess. */
struct P { int a, b; };
int main(void) {
    int c1 = {1};                    /* C1 Done when */
    int c2 = 1;                      /* C2 Done when */
    static int c3 = {3};             /* C3 static, braced, one element */
    static int c4 = 4;               /* C4 static, unbraced */
    const int c5 = {5};              /* C5 qualified */
    int *c6 = {&c2};                 /* C6 pointer, braced */
    static int *c7 = {&c3};          /* C7 static pointer, braced */
    int c8[2] = {1, 2};              /* C8 array: two values are not excess */
    struct P c9 = {1, 2};            /* C9 struct */
    static int c10[2] = {1, 2};      /* C10 static array */
    const struct P c11 = {1, 2};     /* C11 qualified struct */
    const int c12[2] = {1, 2};       /* C12 qualified array */
    if (c1 != 1) return 1;
    if (c2 != 1) return 2;
    if (c3 != 3) return 3;
    if (c4 != 4) return 4;
    if (c5 != 5) return 5;
    if (*c6 != 1) return 6;
    if (*c7 != 3) return 7;
    if (c8[0] + c8[1] != 3) return 8;
    if (c9.a + c9.b != 3) return 9;
    if (c10[0] + c10[1] != 3) return 10;
    if (c11.a + c11.b != 3) return 11;
    if (c12[0] + c12[1] != 3) return 12;
    return 0;
}
