/* LANG-6.9-02 — an identifier with internal linkage that is used in an
 * expression shall have exactly one external definition in the translation
 * unit (6.9p3). `static` linkage does not reach another TU, so an undefined
 * one has nowhere it could come from — and without this diagnostic wvmcc
 * emitted the call as an `env.helper` import, giving the name the external
 * visibility `static` exists to deny. */
static void helper(void);

int main(void) {
    helper();
    return 0;
}
