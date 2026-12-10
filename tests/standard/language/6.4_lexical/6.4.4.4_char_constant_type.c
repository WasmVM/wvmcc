/* LANG-6.4.4.4-02 — 6.4.4.4p10: an integer character constant has type int,
 * and one holding a single character or escape sequence has the value a char
 * object with that value has when converted to int (char is signed in wvmcc,
 * docs/spec.md). 'A' == 65 and the type in _Generic are in
 * 5.2.1_execution_charset_values.c and 6.5.1.1_generic_selection.c.
 * Verify=static-assert. */
_Static_assert(sizeof('A') == sizeof(int), "a character constant has the size of int");
_Static_assert('\xff' == -1, "'\\xff' is (int)(char)0xff");
