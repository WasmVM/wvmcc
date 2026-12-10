/* 6.7.7_sizeof_type_name_pointer_to_array.c — LANG-6.7.7-01 (#282).
 * Verify=run, exit 0. In a sizeof operand, a type name with a parenthesized
 * abstract declarator denotes its full type (6.7.7p2, 6.5.3.4p2): `int
 * (*[2])[3]` is an array of 2 pointers to int[3], and the compound literal of
 * `sizeof (int (*)[2]){ &a }[0]` is a pointer to int[2], so `[0]` is an
 * int[2] (6.5.2.5p4). Each row returns its own code; the expected values are
 * host cc's. Before #282 rows R1-R2 gave 8 and 4; C1-C2 are controls. */
int main(void) {
    int a[2] = { 5, 7 };
    (void)a;
    if (sizeof(int (*[2])[3]) != 16) return 1;                         /* R1 type name */
    if (sizeof (int (*)[2]){ &a }[0] != 8) return 2;                   /* R2 compound literal */
    if (sizeof(*(int (*)[2]){ &a }) != 8) return 3;                    /* C1 parenthesized expression */
    if (sizeof(int (*)[2]) != 8) return 4;                             /* C2 outermost pointer */
    return 0;
}
