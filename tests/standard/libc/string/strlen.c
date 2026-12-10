/* tests/standard/libc/string/strlen.c — LIBC-string-strlen-01. Verify=exit.
 * 7.24.6.3: the number of characters before the terminating null. */
#include <string.h>

static char buf[128];

int main(void) {
    if (strlen("") != 0) return 1;
    if (strlen("a") != 1) return 2;
    if (strlen("abcde") != 5) return 3;

    /* An embedded null terminates the string, whatever follows it. */
    {
        static const char embedded[] = "ab\0cd";
        if (strlen(embedded) != 2) return 4;
    }

    /* Longer than any plausible word-at-a-time stride. */
    if (strlen("the quick brown fox jumps over the lazy dog, twice over") != 55)
        return 5;

    memset(buf, 'q', 100);
    buf[100] = '\0';
    if (strlen(buf) != 100) return 6;

    /* strnlen (7.24.6.4, Annex K in spirit): bounded by the limit. */
    if (strnlen(buf, 10) != 10) return 7;
    if (strnlen("abc", 10) != 3) return 8;
    return 0;
}
