/* 6.7.7_sizeof_type_name_function_layer.c — LANG-6.7.7-01 (#285).
 * Verify=run, exit 0. In a sizeof operand, a type name whose parenthesized
 * abstract declarator has a function layer denotes its full type (6.7.7p2,
 * 6.5.3.4p2): `int (*[2])(int)` is an array of 2 pointers to function, not
 * one pointer. Each row returns its own code; the expected values are host
 * cc's. Before #285 rows A1-A4 gave 8 and the _Static_assert (an integer
 * constant expression, 6.6p6) failed; C1-C4, whose outermost layer is a
 * pointer, are controls. */
_Static_assert(sizeof(int (*[2])(int)) == 16, "array of function pointers");

int main(void) {
    if (sizeof(int (*[2])(int)) != 16) return 1;                       /* A1 array of function pointers */
    if (sizeof(int (*[3])(void)) != 24) return 2;                      /* A2 array of function pointers */
    if (sizeof(int *(*[2])(int)) != 16) return 3;                      /* A3 array of pointers to function returning a pointer */
    if (sizeof(int (*(*[3])(int))[2]) != 24) return 4;                 /* A4 the same, returning a pointer to array */
    if (sizeof(int (*)(int)) != 8) return 5;                           /* C1 pointer to function */
    if (sizeof(int *(*)(int)) != 8) return 6;                          /* C2 pointer to function returning a pointer */
    if (sizeof(int (*(*)(int))(void)) != 8) return 7;                  /* C3 pointer to function returning a function pointer */
    if (sizeof(int (**)(int)) != 8) return 8;                          /* C4 pointer layers */
    return 0;
}
