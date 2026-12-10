/* 6.5.6_int_plus_array_controls.c — LANG-6.5.6-05 (#284), controls.
 * Verify=run, exit 0. `arr + n`, `arr - n` and `ptr + n` keep giving the
 * element host cc gives, for a local, a file-scope and a block-scope extern
 * array. `arr - n` subtracts a negative integer so that no pointer before
 * the start of the array is formed (6.5.6p8). Each row returns its own code. */
int ga[3] = { 10, 20, 30 };
int main(void) {
    int la[3] = { 10, 20, 30 };
    int *p = la;
    extern int ea[3];
    if (*(la + 1) != 20) return 1;      /* C1 local arr + n */
    if (*(la - -1) != 20) return 2;     /* C2 local arr - n */
    if (*(ga + 2) != 30) return 3;      /* C3 file-scope arr + n */
    if (*(ga - -2) != 30) return 4;     /* C4 file-scope arr - n */
    if (*(ea + 1) != 20) return 5;      /* C5 block extern arr + n */
    if (*(ea - -1) != 20) return 6;     /* C6 block extern arr - n */
    if (*(p + 2) != 30) return 7;       /* C7 ptr + n */
    return 0;
}
int ea[3] = { 10, 20, 30 };
