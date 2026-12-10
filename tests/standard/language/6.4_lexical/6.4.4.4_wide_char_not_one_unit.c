/* LANG-6.4.4.4-05 (#168): wvmcc rejects a wide character constant whose
 * character does not fit in one code unit of its type (6.4.4.4p11 leaves the
 * value implementation-defined; see docs/spec.md). U+1F600 needs a UTF-16
 * surrogate pair, so it is not one char16_t. */
int main(void) { return u'\U0001F600' == 0; }
