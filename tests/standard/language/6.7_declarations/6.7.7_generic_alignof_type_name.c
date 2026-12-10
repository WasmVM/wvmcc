/* 6.7.7_generic_alignof_type_name.c — LANG-6.7.7-01 (#263).
 * Verify=run, exit 0. A type name with a parenthesized abstract declarator
 * (6.7.7p2) in a _Generic association (6.5.1.1p2) and in _Alignof
 * (6.5.3.4p3): a pointer to a function, to an array, and pointer layers. Each
 * -DROW=n returns 0 when the value equals host cc's (in the row's comment),
 * else 1. Before #263 rows 1-7 did not compile; rows 8-14 are controls. */
int f(int x) { return x; }

int main(void) {
    int (*fp)(int) = f;
    int (**fpp)(int) = &fp;
    int a2[2] = { 5, 7 };
    int (*pa)[2] = &a2;
    char *cp = 0;
    (void)fp; (void)fpp; (void)pa; (void)cp;
#if ROW == 1    /* a function designator: 3 */
    return _Generic(f, int (*)(int): 3, default: 0) == 3 ? 0 : 1;
#elif ROW == 2  /* a pointer to function, the parameter type compared: 3 */
    return _Generic(fp, int (*)(long): 1, int (*)(int): 3, default: 0) == 3 ? 0 : 1;
#elif ROW == 3  /* a pointer to array, the bound compared: 3 */
    return _Generic(pa, int (*)[3]: 1, int (*)[2]: 3, default: 0) == 3 ? 0 : 1;
#elif ROW == 4  /* pointer layers: 3 */
    return _Generic(fpp, int (*)(int): 1, int (**)(int): 3, default: 0) == 3 ? 0 : 1;
#elif ROW == 5  /* _Alignof, a pointer to function: 8 */
    return _Alignof(int (*)(int)) == 8 ? 0 : 1;
#elif ROW == 6  /* _Alignof, a pointer to array: 8 */
    return _Alignof(char (*)[3]) == 8 ? 0 : 1;
#elif ROW == 7  /* _Alignof, pointer layers: 8 */
    return _Alignof(char (**)(void)) == 8 ? 0 : 1;
#elif ROW == 8  /* control: 3 */
    return _Generic((int*)0, int *: 3, default: 0) == 3 ? 0 : 1;
#elif ROW == 9  /* control: 3 */
    return _Generic(cp, char *: 3, int *: 1, default: 0) == 3 ? 0 : 1;
#elif ROW == 10 /* control: 3 */
    return _Generic(1L, int: 1, long: 3, default: 0) == 3 ? 0 : 1;
#elif ROW == 11 /* control: 8 */
    return _Alignof(int *) == 8 ? 0 : 1;
#elif ROW == 12 /* control: 1 */
    return _Alignof(char[3]) == 1 ? 0 : 1;
#elif ROW == 13 /* control: 8 */
    return _Alignof(double) == 8 ? 0 : 1;
#elif ROW == 14 /* control: 8 */
    return _Alignof(char **) == 8 ? 0 : 1;
#endif
}
