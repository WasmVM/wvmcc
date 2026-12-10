/* 6.7.2.3_enum_tag_redefinition.c — LANG-6.7.2.3-06 (#241). Verify=compile-fail.
 * A second definition of an enumeration tag in one scope is still an error
 * (6.7.2.3p1); control for 6.7.2.3_enum_tag_reference.c, which shows a later
 * `enum E` without a list is a reference to the first definition, not this. */
enum E { A, B };
enum E { C };
int main(void) { return 0; }
