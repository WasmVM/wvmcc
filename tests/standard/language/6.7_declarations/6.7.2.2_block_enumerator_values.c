/* #173 (Owner 2026-10-26) — inside a function, an enumerator whose value
 * refers to earlier enumerators must get the C17 value, as at file scope
 * (6.7.2.2p3). Before #173, `B = A * 5` silently became 3 (the previous value
 * plus one), so `int x[B]` had 3 elements. Host cc gives the values below. */
int main(void) {
    enum { A = 2, B = A * 5, C = B + 1, D };
    int x[B];
    if (B != 10) return 1;
    if (C != 11) return 2;
    if (D != 12) return 3;
    if (sizeof x != 40) return 4;
    if (sizeof(int[C]) != 44) return 5;
    return 0;
}
