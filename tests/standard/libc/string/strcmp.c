/* tests/standard/libc/string/strcmp.c — LIBC-string-strcmp-01. Verify=exit.
 * 7.24.4.2 / 7.24.4.4: the sign of the difference at the first differing
 * character. The magnitude is unspecified, so only the sign is checked. */
#include <string.h>

int main(void) {
    if (strcmp("wvmcc", "wvmcc") != 0) return 1;
    if (!(strcmp("a", "b") < 0)) return 2;
    if (!(strcmp("b", "a") > 0)) return 3;

    /* A prefix compares less than the longer string (the null is the smaller
     * character), and the comparison is on unsigned char values. */
    if (!(strcmp("abc", "ab") > 0)) return 4;
    if (!(strcmp("ab", "abc") < 0)) return 5;
    if (!(strcmp("", "a") < 0)) return 6;
    if (strcmp("", "") != 0) return 7;

    /* Differing late in a long string. */
    if (!(strcmp("the quick brown fox jumps over the lazy dog",
                 "the quick brown fox jumps over the lazy dot") < 0)) return 8;

    /* strncmp stops at n. */
    if (strncmp("abcdef", "abcxyz", 3) != 0) return 9;
    if (!(strncmp("abcdef", "abcxyz", 4) < 0)) return 10;
    if (strncmp("abc", "abc", 100) != 0) return 11;
    return 0;
}
