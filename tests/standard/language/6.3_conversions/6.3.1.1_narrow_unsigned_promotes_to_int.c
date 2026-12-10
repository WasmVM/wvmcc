/* #316 — 6.3.1.1p2: an unsigned char, unsigned short or char16_t operand is
 * promoted to int, because int represents all of its values. Compared with a
 * negative int, the comparison is therefore signed (6.5.8p3, 6.3.1.8). wvmcc
 * treated a narrow unsigned operand as making the operation unsigned, so
 * `(unsigned char)1 > -1` was 0.
 * Verify=exit: returns 0 on success, distinct non-zero on the first failed
 * check. The sources are volatile so nothing can be folded at compile time. */

volatile unsigned char  uc = 1;
volatile unsigned short us = 1;
volatile int            neg = -1;

int main(void) {
    /* The rows reported in #316. */
    if (!((unsigned char)1 > -1)) return 1;
    if (!(uc > -1)) return 2;
    if (!(us > -1)) return 3;
    if (!((unsigned short)1 > -1)) return 4;
    if (!(u'a' > -1)) return 5;

    /* The other relational operators take the same path. */
    if (uc < neg) return 6;
    if (uc <= neg) return 7;
    if (!(uc >= neg)) return 8;
    if (!(neg < us)) return 9;

    /* Division and remainder with a promoted operand are signed too. */
    if ((unsigned char)(uc * 6) / -2 != -3) return 10;
    if (-7 % (unsigned char)(uc * 7) != 0) return 11;

    /* The result of arithmetic on a promoted operand is int, so a following
     * comparison with 0 is signed too. */
    if (!((uc + -2) < 0)) return 12;
    if (!((uc - 2) < 0)) return 13;
    if (!((uc * -1) < 0)) return 14;
    if (!((uc - (unsigned char)(uc + 1)) < 0)) return 15;
    if (!((us / -1) < 0)) return 16;

    return 0;
}
