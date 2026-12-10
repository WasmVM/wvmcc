/* 6.5.6_block_extern_array.c — LANG-6.5.6-04 (#274).
 * Verify=run, exit 0. An array a block-scope extern declaration names, with
 * the file-scope definition after the function, converts to a pointer to its
 * first element (6.3.2.1p3), so adding an integer to it or subtracting one
 * from it points to another element (6.5.6p8). Each row returns its own code;
 * the expected values are host cc's. Before #274 rows R1 and R3 were
 * rejected ("indirection requires a pointer operand"); C1-C8 are controls.
 * An integer plus an array, `n + arr` (row R2 of #274), is tested in
 * 6.5.6_int_plus_array.c (#284). */
int main(void) {
    extern int ea[3];
    if (*(ea + 1) != 20) return 1;                 /* R1 pointer + integer */
    if (*(ea + 2 - 1) != 20) return 3;             /* R3 pointer - integer */
    if (sizeof ea != 12) return 4;                 /* C1 */
    if (ea[1] != 20) return 5;                     /* C2 */
    if (*ea != 10) return 6;                       /* C3 */
    if (*&ea[2] != 30) return 7;                   /* C4 */
    if (!(ea == &ea[0])) return 8;                 /* C5 */
    if (!(ea + 1 == &ea[1])) return 9;             /* C6 */
    if (((int *)ea)[1] != 20) return 10;           /* C7 */
    int *q = ea;
    if (q[1] != 20) return 11;                     /* C8 */
    return 0;
}

int ea[3] = { 10, 20, 30 };
