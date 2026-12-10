/* tests/standard/libc/string/copy_search.c — LIBC-string-copy-01. Verify=exit.
 * The copying (7.24.2) and searching (7.24.5) functions over inputs long enough
 * to exercise the loops, with many of string.c retained in one program. */
#include <string.h>

static char buf[128];
static char tmp[128];

int main(void) {
    const char *src = "the quick brown fox jumps over the lazy dog, twice over";

    strcpy(buf, src);
    if (strcmp(buf, src) != 0) return 1;

    strncpy(tmp, src, 9);
    tmp[9] = '\0';
    if (strcmp(tmp, "the quick") != 0) return 2;

    strcpy(tmp, "abc");
    strcat(tmp, "defghij");
    if (strcmp(tmp, "abcdefghij") != 0) return 3;

    strcpy(tmp, "abc");
    strncat(tmp, "defghij", 3);
    if (strcmp(tmp, "abcdef") != 0) return 4;

    if (strchr(src, 'z') == 0) return 5;
    if (strchr(src, '#') != 0) return 6;
    if (strrchr(src, 'o') == 0) return 7;
    if (strstr(src, "lazy dog") == 0) return 8;
    if (strstr(src, "lazy cat") != 0) return 9;

    if (strspn("abcxyz", "abc") != 3) return 10;
    if (strcspn("abcxyz", "xyz") != 3) return 11;
    if (strpbrk(src, "z") == 0) return 12;

    memset(buf, 'q', 100);
    buf[100] = '\0';
    if (strlen(buf) != 100) return 13;

    memcpy(tmp, buf, 50);
    if (memcmp(buf, tmp, 50) != 0) return 14;
    if (memchr(buf, 'q', 10) == 0) return 15;
    if (memchr("abc", 'z', 3) != 0) return 16;

    /* memmove must handle overlap (7.24.2.2). */
    strcpy(buf, "0123456789");
    memmove(buf + 2, buf, 8);
    buf[10] = '\0';
    if (strcmp(buf, "0101234567") != 0) return 17;
    return 0;
}
