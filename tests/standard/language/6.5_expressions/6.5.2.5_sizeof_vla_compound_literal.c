/* 6.5.2.5_sizeof_vla_compound_literal.c — LANG-6.5.2.5-03 (#234).
 * Verify=compile-fail. The type name of a compound literal shall not be a
 * variable length array (6.5.2.5p1), also as the operand of sizeof without
 * extra parentheses. Reported once, as for `sizeof ((int[n]){ 0 })`: at the
 * array bound, "variable length array type is not permitted in a compound
 * literal" (T11). */
int f(int n)
{
    return (int)sizeof (int[n]){ 0 };
}
