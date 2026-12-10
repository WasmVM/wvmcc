/* #159, #160 — C17 7.21.6.1p8: %e/%E print the sign of a negative value, and
 * the mantissa always has exactly one nonzero digit before the point — also
 * when rounding carries it from 9.99... up to 10, which moves the carry into
 * the exponent. %g in exponent style goes through the same formatter. The
 * values are read from volatile globals; none of them rounds on an exact tie.
 * Verify=stdout. */
#include <stdio.h>
volatile double m225 = -2.25, p225 = 2.25, msmall = -0.000123, mzero = -0.0;
volatile double c1 = 9.9999, c2 = 9.6, c3 = 99.999, c4 = 9.9999999, c5 = 0.00099999;
volatile double mc1 = -9.9999, mbig = -1e20, nocarry = 9.4;
int main(void) {
    /* Sign (#159). */
    printf("%e\n", m225);
    printf("%E\n", m225);
    printf("%e\n", p225);
    printf("%e\n", msmall);
    printf("%e\n", mzero);
    printf("%g\n", mbig);
    printf("%g\n", m225);
    /* Carry into the exponent (#160). */
    printf("%.3e\n", c1);
    printf("%.0e\n", c2);
    printf("%.2e\n", c3);
    printf("%e\n", c4);
    printf("%.2e\n", c5);
    printf("%.0e\n", nocarry);
    /* Both at once. */
    printf("%.3e\n", mc1);
    return 0;
}
