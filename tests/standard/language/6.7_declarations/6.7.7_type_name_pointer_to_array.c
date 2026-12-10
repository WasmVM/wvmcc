/* 6.7.7_type_name_pointer_to_array.c — LANG-6.7.7-01 (#269).
 * Verify=run, exit 0. A type name whose abstract declarator is a pointer to
 * an array, `int (*)[2]`, denotes that type in a compound literal and in a
 * cast (6.7.7p2, 6.5.2.5p4, 6.5.4p5): the pointee is the array, so `*` of it
 * is an array that can be subscripted, its size is the array's, and pointer
 * arithmetic moves by the array's size. Each row returns its own code; the
 * expected values are host cc's. Before #269 rows U1-U7 failed (U1-U3, U6:
 * "subscripted value is not an array or pointer"; U4, U5, U7: wrong value);
 * V1-V6 are controls. */
int f(int x) { return x; }

int main(void) {
    int a[2] = { 5, 7 };
    int a3[3] = { 1, 2, 3 };
    int a4[4] = { 1, 2, 3, 4 };
    void *v = &a;
    void *v4 = a4;
    int x = 7, y = 4;
    if ((*(int (*)[2]){ &a })[1] != 7) return 1;                       /* U1 compound literal */
    if ((*(int (*)[2])v)[1] != 7) return 2;                            /* U2 cast */
    if ((*(int (*)[3]){ &a3 })[2] != 3) return 3;                      /* U3 6.7.7p3 (d) */
    if (sizeof(*(int (*)[2]){ &a }) != 8) return 4;                    /* U4 pointee size, literal */
    if (sizeof(*(int (*)[2])v) != 8) return 5;                         /* U5 pointee size, cast */
    if ((*((int (*)[2])v4 + 1))[0] != 3) return 6;                     /* U6 cast, stride */
    int (*p)[2] = ++(int (*)[2]){ (int (*)[2])a4 };
    if ((*p)[0] != 3) return 7;                                        /* U7 ++, stride */
    if (*(int *){ &x } != 7) return 8;                                 /* V1 (int *) */
    if ((int[3]){ 1, 2, 3 }[2] != 3) return 9;                         /* V2 (int[3]) */
    int (*fp)(int) = (int (*)(int)){ f };
    if (fp(3) != 3) return 10;                                         /* V3 pointer to function */
    int (*q)[2] = (int (*)[2])&a;
    if ((*q)[1] != 7) return 11;                                       /* V4 declared type */
    if (*(int *[3]){ &y, &y, &y }[2] != 4) return 12;                  /* V5 6.7.7p3 (c) */
    if (((int *)v)[1] != 7) return 13;                                 /* V6 cast, no parentheses */
    return 0;
}
