/* LANG-6.2.7-05 (#349, row 3) — the composite type of a VLA type and another
 * array type (C17 6.2.7p3). The result of the conditional operator points to
 * the composite type (6.5.15p6). Here one type is a VLA whose size is specified and
 * the other an array of unknown size, so the composite type is a VLA of that
 * size (3).
 * Registered as deferred: wvmcc builds no composite type. */
int main(void) {
    volatile int n = 3;
    int (*p)[] = 0;
    return sizeof *(1 ? p : (int (*)[n])0) == 3 * sizeof(int) ? 0 : 1;
}
