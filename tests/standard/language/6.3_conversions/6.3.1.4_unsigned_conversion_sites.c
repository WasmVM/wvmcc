/* #156 — 6.3.1.4p1/p2, 6.3.1.3p1: a conversion to or from an unsigned integer
 * type keeps every value the destination can represent, at every site that
 * converts as if by assignment — not only at an explicit cast. Floating ->
 * unsigned used the signed truncation (saturating at INT32_MAX / INT64_MAX);
 * unsigned -> floating and uint32_t -> uint64_t treated the source as signed
 * everywhere but the cast and the binary operators. Verify=exit: returns 0 on
 * success, distinct non-zero on the first failed check. The sources are
 * volatile so no conversion can be folded at compile time. */
#include <stdint.h>

volatile double   vd   = 3000000000.0;           /* 2^31 <= vd < 2^32 */
volatile float    vf   = 3000000000.0f;
volatile double   vd63 = 9223372036854775808.0;  /* 2^63 */
volatile double   vneg = -1.0;
volatile uint32_t vu   = 3000000000u;
volatile uint64_t vu63 = 9223372036854775808ull;

struct SU { uint32_t m; };
struct SD { double m; };

static uint32_t ret_u32(double d) { return d; }
static uint64_t ret_u64(double d) { return d; }
static uint32_t arg_u32(uint32_t x) { return x; }
static double   ret_dbl(uint32_t u) { return u; }
static double   arg_dbl(double x) { return x; }
static uint64_t ret_wide(uint32_t u) { return u; }

int main(void) {
    /* Floating -> unsigned. */
    if ((uint32_t)vd != 3000000000u) return 1;
    { uint32_t x = vd;         if (x != 3000000000u) return 2; }
    { uint32_t x; x = vd;      if (x != 3000000000u) return 3; }
    if (ret_u32(vd) != 3000000000u) return 4;
    if (arg_u32(vd) != 3000000000u) return 5;
    { uint32_t (*fp)(uint32_t) = arg_u32;
      if (fp(vd) != 3000000000u) return 6; }
    { struct SU s = { vd };    if (s.m != 3000000000u) return 7; }
    { struct SU s; s.m = vd;   if (s.m != 3000000000u) return 8; }
    { uint32_t x = vf;         if (x != 3000000000u) return 9; }
    { uint64_t x = vd63;       if (x != 9223372036854775808ull) return 10; }
    if (ret_u64(vd63) != 9223372036854775808ull) return 11;

    /* Unsigned -> floating. */
    { double x = vu;           if (x != 3000000000.0) return 12; }
    { double x; x = vu;        if (x != 3000000000.0) return 13; }
    if (ret_dbl(vu) != 3000000000.0) return 14;
    if (arg_dbl(vu) != 3000000000.0) return 15;
    { struct SD s = { vu };    if (s.m != 3000000000.0) return 16; }
    { double x = vu63;         if (x != 9223372036854775808.0) return 17; }

    /* uint32_t -> uint64_t zero-extends. */
    { uint64_t w = vu;         if (w != 3000000000ull) return 18; }
    { uint64_t w; w = vu;      if (w != 3000000000ull) return 19; }
    if (ret_wide(vu) != 3000000000ull) return 20;

    /* _Bool is not converted with the unsigned truncation: -1.0 is nonzero,
     * so it becomes 1 (6.3.1.2), not a saturated 0. */
    { _Bool b = vneg;          if (b != 1) return 21; }
    { _Bool b; b = vneg;       if (b != 1) return 22; }

    return 0;
}
