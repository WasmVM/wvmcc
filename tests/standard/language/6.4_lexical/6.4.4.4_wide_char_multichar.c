/* LANG-6.4.4.4-05 (#168): wvmcc rejects a wide character constant holding
 * more than one character (6.4.4.4p11 leaves its value implementation-
 * defined; see docs/spec.md). */
int main(void) { return L'ab' == 0; }
