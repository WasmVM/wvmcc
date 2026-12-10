/* 6.5.6_int_plus_array.c — LANG-6.5.6-05 (#284).
 * Verify=run, exit 0. An array operand of `+` converts to a pointer to its
 * first element (6.3.2.1p3), so an integer plus an array, `n + arr`, points
 * to another element (6.5.6p8) and can be dereferenced: a local array (R1), a
 * file-scope array (R2), and an array a block-scope extern declaration names,
 * defined after the function (R3). Each row returns its own code; the
 * expected values are host cc's. Before #284 every row was rejected
 * ("indirection requires a pointer operand"). */
int ga[3] = { 10, 20, 30 };
int main(void) {
    int la[3] = { 10, 20, 30 };
    extern int ea[3];
    if (*(1 + la) != 20) return 1;      /* R1 local */
    if (*(2 + ga) != 30) return 2;      /* R2 file scope */
    if (*(1 + ea) != 20) return 3;      /* R3 block-scope extern, defined after */
    return 0;
}
int ea[3] = { 10, 20, 30 };
