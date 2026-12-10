/* LANG-6.7.3-07 (function half, negative, block scope) — same rule as
 * 6.7.3_qualified_function_type.c, one scope in. Qualifying a function type is
 * undefined (C17 6.7.3p10), and the rule does not care where the declaration
 * sits; the check originally ran only at file scope. Issue #119.
 *
 * The typedef-name here is declared *inside the block*, which is the harder of
 * the two cases: resolving it needs the block-scope typedef stack, not just a
 * scan of the translation unit's externals. The file-scope-typedef variant is
 * covered by the unit test.
 *
 * Positive control lives in 6.7.3_qualified_return_type.c, whose main() also
 * declares a block-scope prototype with a qualified *return* type — that must
 * still compile, so this row cannot pass merely by rejecting everything. */
int main(void) {
    typedef int F(void);

    const F g; /* undefined: the const qualifies the function type F itself */

    return 0;
}
