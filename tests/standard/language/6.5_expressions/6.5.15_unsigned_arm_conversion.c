/* #158 — 6.5.15p5: the second and third operands of `?:` undergo the usual
 * arithmetic conversions, and each converts with its own signedness. An
 * unsigned arm converted to a floating common type used the signed int->float
 * form, and a uint32_t arm widened to a 64-bit common type was sign-extended.
 * The result type follows the same conversions: with two int-wide integer
 * operands of which one is unsigned, the result is unsigned whichever arm it
 * is in — it used to take the then-arm's type, so `c ? -1 : u` was `int`.
 * Verify=exit: returns 0 on success, distinct non-zero on the first failed
 * check. The sources are volatile so nothing can be folded at compile time. */
#include <stdint.h>

volatile int      c1   = 1, c0 = 0;
volatile uint32_t vu   = 3000000000u;            /* > INT32_MAX */
volatile uint64_t vu63 = 9223372036854775808ull; /* 2^63 */
volatile double   vd   = 0.5;
volatile int      vm1  = -1;
volatile long     vlm1 = -1;
volatile unsigned long vul = 5;
volatile unsigned char vuc = 200;

int main(void) {
    /* Unsigned arm -> floating common type, in either position. */
    { double x = c1 ? vu : 0.5;          if (x != 3000000000.0) return 1; }
    { double x = c0 ? 0.5 : vu;          if (x != 3000000000.0) return 2; }
    { double x = c1 ? vu63 : vd;         if (x != 9223372036854775808.0) return 3; }

    /* uint32_t arm -> 64-bit common type zero-extends. */
    { int64_t x = c1 ? vu : (int64_t)0;  if (x != 3000000000LL) return 4; }
    { int64_t x = c0 ? (int64_t)0 : vu;  if (x != 3000000000LL) return 5; }

    /* Result type: unsigned when either int-wide operand is unsigned. */
    { double x = c1 ? vm1 : vu;          if (x != 4294967295.0) return 6; }
    { uint64_t w = c1 ? vm1 : vu;        if (w != 4294967295ull) return 7; }
    if (!((c1 ? vm1 : vu) > 0)) return 8;
    { double x = c1 ? vlm1 : vul;        if (x != 18446744073709551615.0) return 9; }

    /* A sub-int unsigned operand promotes to int, so the result stays int. */
    { int64_t w = c1 ? vm1 : vuc;        if (w != -1) return 10; }
    { int64_t w = c0 ? vuc : vm1;        if (w != -1) return 11; }

    return 0;
}
