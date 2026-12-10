/* #157 — C17 7.21.6.1p8: %f/%F print the integral part of the value in full.
 * From 2^63 up the integral part used to saturate (the formatter's own
 * `(unsigned long)` cast, #156), and from 2^64 up it cannot be represented in
 * unsigned long at all, so the output was garbage. These values are integers,
 * so every digit is exact and pinned. Verify=stdout. */
#include <stdio.h>
#include <float.h>
volatile double p63    = 9223372036854775808.0;   /* 2^63 */
volatile double below  = 18446744073709549568.0;  /* largest double < 2^64 */
volatile double p64    = 18446744073709551616.0;  /* 2^64 */
volatile double p65    = 36893488147419103232.0;  /* 2^65 */
volatile double e20    = 1e20;
volatile double e100   = 1e100;
volatile double maxd   = DBL_MAX;
int main(void) {
    printf("%.1f\n", p63);
    printf("%.1f\n", below);
    printf("%.1f\n", p64);
    printf("%.1f\n", -p64);
    printf("%.0f\n", p65);
    printf("%f\n", e20);
    printf("%F\n", e100);
    printf("%.3f\n", -maxd);
    printf("[%30.2f]\n", 1e25);
    printf("[%-30.2f]\n", 1e25);
    return 0;
}
