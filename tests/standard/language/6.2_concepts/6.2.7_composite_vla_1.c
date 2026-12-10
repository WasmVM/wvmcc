/* LANG-6.2.7-05 (#349, row 1) — the composite type of a VLA type and another
 * array type (C17 6.2.7p3). The result of the conditional operator points to
 * the composite type (6.5.15p6). Here one type is an array of known constant size,
 * so the composite type is an array of that size (4).
 * Registered as deferred: wvmcc builds no composite type. */
int main(void) {
    volatile int n = 3;
    return sizeof *(1 ? (int (*)[n])0 : (int (*)[4])0) == 4 * sizeof(int) ? 0 : 1;
}
