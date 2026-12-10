/* #173 — an enumeration constant is an integer constant expression (C17
 * 6.6p6), so an array bounded by one is an ordinary array at block scope too,
 * not a VLA (Owner 2026-10-26). Before #173, inside a function, wvmcc treated
 * these as VLAs: sizeof gave 4 and the compound literal was rejected. The
 * expected values are the C17 ones (host cc gives the same). */
enum { N = 3 };
int g[N];                                   /* file scope: unchanged */
int main(void) {
    int b[N];
    enum { M = 4 };
    int c[M];
    int *q = (int[N]){1, 2, 3};
    if (sizeof g != 12) return 1;
    if (sizeof b != 12) return 2;
    if (sizeof(int[N]) != 12) return 3;
    if (sizeof c != 16) return 4;
    if (sizeof(int[M]) != 16) return 5;
    if (q[2] != 3) return 6;
    b[N - 1] = 7;
    c[M - 1] = 8;
    return b[2] + c[3] == 15 ? 0 : 7;
}
