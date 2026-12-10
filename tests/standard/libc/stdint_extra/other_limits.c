/* LIBC-stdint-other-limits-01 — limit macros for the "other" integer types
 * under wvmcc's LP64 model (7.20.3): SIZE_MAX, PTRDIFF_*, INTPTR_*, INTMAX_*,
 * SIG_ATOMIC_*, WCHAR_*, WINT_*. Verify=static-assert. */
#include <stdint.h>

_Static_assert(SIZE_MAX == 0xFFFFFFFFFFFFFFFFULL, "SIZE_MAX is 64-bit (LP64)");
_Static_assert(PTRDIFF_MAX == 9223372036854775807L, "PTRDIFF_MAX 2^63-1");
_Static_assert(PTRDIFF_MIN == -9223372036854775807L - 1, "PTRDIFF_MIN -2^63");
_Static_assert(INTPTR_MAX == 9223372036854775807L, "INTPTR_MAX 2^63-1");
_Static_assert(INTPTR_MIN == -9223372036854775807L - 1, "INTPTR_MIN -2^63");
_Static_assert(UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFULL, "UINTPTR_MAX 2^64-1");
_Static_assert(INTMAX_MAX == 9223372036854775807L, "INTMAX_MAX 2^63-1");
_Static_assert(UINTMAX_MAX == 0xFFFFFFFFFFFFFFFFULL, "UINTMAX_MAX 2^64-1");

/* #176: 7.20.3p3-p5. Record what <stdint.h> says, then check it against the
 * types themselves and against <wchar.h>, which defines WCHAR_* as well. */
enum {
    S_WCHAR_MIN_IS_INT = _Generic(WCHAR_MIN, int: 1, default: 0),
    S_WCHAR_MAX_IS_INT = _Generic(WCHAR_MAX, int: 1, default: 0),
    S_WCHAR_MIN = WCHAR_MIN,
    S_WCHAR_MAX = WCHAR_MAX,
};
#undef WCHAR_MIN
#undef WCHAR_MAX
#include <signal.h>
#include <stddef.h>
#include <wchar.h>

/* sig_atomic_t: int, 32-bit signed (7.20.3p3; the macros have type int). */
_Static_assert(SIG_ATOMIC_MIN == -2147483647 - 1, "SIG_ATOMIC_MIN");
_Static_assert(SIG_ATOMIC_MAX == 2147483647, "SIG_ATOMIC_MAX");
_Static_assert(_Generic(SIG_ATOMIC_MIN, int: 1, default: 0), "SIG_ATOMIC_MIN has type int");
_Static_assert(_Generic(SIG_ATOMIC_MAX, int: 1, default: 0), "SIG_ATOMIC_MAX has type int");
_Static_assert(sizeof(sig_atomic_t) * 8 == 32, "sig_atomic_t is 32-bit");
_Static_assert((sig_atomic_t)-1 < 0, "sig_atomic_t is signed");

/* wchar_t: int, 32-bit signed (7.20.3p4). */
_Static_assert(S_WCHAR_MIN == -2147483647 - 1, "WCHAR_MIN from <stdint.h>");
_Static_assert(S_WCHAR_MAX == 2147483647, "WCHAR_MAX from <stdint.h>");
_Static_assert(S_WCHAR_MIN_IS_INT && S_WCHAR_MAX_IS_INT, "WCHAR_* from <stdint.h> have type int");
_Static_assert(S_WCHAR_MIN == WCHAR_MIN && S_WCHAR_MAX == WCHAR_MAX, "<stdint.h> and <wchar.h> agree");
_Static_assert(sizeof(wchar_t) * 8 == 32, "wchar_t is 32-bit");
_Static_assert((wchar_t)-1 < 0, "wchar_t is signed");

/* wint_t: unsigned int, 32-bit (7.20.3p5; the macros have type unsigned int). */
_Static_assert(WINT_MIN == 0, "WINT_MIN");
_Static_assert(WINT_MAX == 4294967295U, "WINT_MAX");
_Static_assert(_Generic(WINT_MIN, unsigned int: 1, default: 0), "WINT_MIN has type unsigned int");
_Static_assert(_Generic(WINT_MAX, unsigned int: 1, default: 0), "WINT_MAX has type unsigned int");
_Static_assert(sizeof(wint_t) * 8 == 32, "wint_t is 32-bit");
_Static_assert((wint_t)-1 == WINT_MAX, "WINT_MAX is wint_t's maximum");

int main(void) { return 0; }
