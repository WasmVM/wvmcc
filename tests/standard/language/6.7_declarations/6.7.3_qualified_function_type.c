/* LANG-6.7.3-07 (function half, negative) — if the specification of a function
 * type includes any type qualifiers, the behavior is undefined (C17 6.7.3p10).
 * A specifier-list can only name a function type through a typedef-name, and
 * the qualifier attaches to the type the specifiers name, before the declarator
 * derives anything from it. wvmcc rejects such a declaration. Issue #118.
 *
 * This is the negative control for 6.7.3_qualified_return_type.c: it keeps the
 * diagnostic pinned to the real rule, so the fix that made a qualified *return*
 * type compile cannot be mistaken for the check having been switched off. */
typedef int F(void);

const F g; /* undefined: the const qualifies the function type F itself */

int main(void) {
    return 0;
}
