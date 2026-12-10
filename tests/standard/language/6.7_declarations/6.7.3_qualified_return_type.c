/* LANG-6.7.3-07 (function half, positive) — a qualifier in the declaration-
 * specifiers qualifies the type the specifiers name, not the type the
 * declarator derives from it (C17 6.7.3p10). A bodyless declaration whose
 * return type is qualified therefore has no qualifier on its *function* type
 * and is well-formed: in `const char *tag(void);` the const qualifies `char`.
 * Issue #118, where such prototypes — `const char *strerror(int);` among them —
 * were wrongly rejected. */

const char *tag(void);        /* prototype: qualified pointee of return type */
const int answer(void);       /* prototype: qualified scalar return type */
volatile char *vtag(void);    /* any qualifier, not just const */
const char *pick(int), *cp;   /* qualified specifiers, mixed declarator list */

const char *tag(void) { return "wvmcc"; }
const int answer(void) { return 42; }
volatile char *vtag(void) { return 0; }
const char *pick(int n) { return n ? "yes" : "no"; }

int main(void) {
    const char *t = tag();
    if (t[0] != 'w') return 1;
    if (answer() != 42) return 2;
    if (vtag() != 0) return 3;
    if (pick(1)[0] != 'y') return 4;
    cp = pick(0);
    if (cp[0] != 'n') return 5;
    return 0;
}
