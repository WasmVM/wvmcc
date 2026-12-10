/* LANG-6.4.4.2-02 — 6.4.4.2p3: a hexadecimal floating constant is correctly
 * rounded when FLT_RADIX is a power of 2; wvmcc rounds a decimal floating
 * constant to nearest as well. #292: a float (`f`) constant was converted to
 * double first and then to float, so a value just above the midpoint of two
 * floats rounded to the midpoint and then, ties-to-even, down.
 *
 * Both constants below are 1 + 2^-24 + a little: the nearest float is
 * 1 + 2^-23 (0x3f800001). Each is checked in an automatic and a static
 * object. Verify=exit: 0 on success, otherwise the failing row's number. */
#include <string.h>

static unsigned int bits(float f) { unsigned int u; memcpy(&u, &f, sizeof u); return u; }

static const float s_hex = 0x1.000001000000001p0f;  /* 1 + 2^-24 + 2^-60 */
static const float s_dec = 1.00000005960464478f;

int main(void) {
    float a_hex = 0x1.000001000000001p0f;
    float a_dec = 1.00000005960464478f;
    if (bits(a_hex) != 0x3f800001u) return 1;
    if (bits(s_hex) != 0x3f800001u) return 2;
    if (bits(a_dec) != 0x3f800001u) return 3;
    if (bits(s_dec) != 0x3f800001u) return 4;
    return 0;
}
