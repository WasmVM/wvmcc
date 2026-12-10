/* LANG-6.4.5-04 — 6.4.5p6: a zero byte is appended to a string literal, and
 * the result initializes an array of static storage duration; 6.7.9p14, p21:
 * a char array initialized by a shorter literal has its remaining elements
 * zero. sizeof of string literals is in 5.2.1_null_character_terminates.c
 * and 6.4.5_wide_literal_values.c. Verify=exit: 0 on success, otherwise the
 * failing row's number. */
static char s[] = "abc";
static const char t[5] = "ab";

int main(void) {
    if (sizeof s != 4 || s[3] != 0) return 1;
    if (t[0] != 'a' || t[1] != 'b') return 2;
    if (t[2] != 0 || t[3] != 0 || t[4] != 0) return 3;
    return 0;
}
