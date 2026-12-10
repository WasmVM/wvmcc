/* #316 — 6.5.7p3: the integer promotions are performed on each operand of a
 * shift separately, and the result has the type of the promoted left operand;
 * the usual arithmetic conversions are not performed. A shift whose operands
 * have different widths (an int shifted by a long count) produced a 64-bit
 * value where the int result was expected, and the module failed validation.
 * Verify=exit: returns 0 on success, distinct non-zero on the first failed
 * check. The sources are volatile so nothing can be folded at compile time. */

volatile int           i  = 1;
volatile int           i64v = 64;
volatile int           ineg = -64;
volatile unsigned      u  = 0x80000000u;
volatile unsigned char uc = 1;
volatile long          n3 = 3;
volatile long          n28 = 28;

int main(void) {
    /* The row reported in #316: int << long. */
    int x = i;
    long n = n3;
    if ((x << n) != 8) return 1;

    /* >> with a long count, signed and unsigned left operands. */
    if ((i64v >> n3) != 8) return 2;
    if ((ineg >> n3) != -8) return 3;
    if ((u >> n28) != 8u) return 4;

    /* A promoted unsigned char left operand. */
    if ((uc << n3) != 8) return 5;

    /* Compound assignment with a long count. */
    int a = i;
    a <<= n3;
    if (a != 8) return 6;
    int b = i64v;
    b >>= n3;
    if (b != 8) return 7;

    /* The result is int-typed whatever the count's type. */
    if (sizeof(x << n) != sizeof(int)) return 8;

    return 0;
}
