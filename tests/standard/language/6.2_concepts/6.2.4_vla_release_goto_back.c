/* LANG-6.2.4-07 (#294) — 6.2.4p7 and its footnote 35: jumping to a point in
 * the same block before a VLA's declaration leaves the scope of the
 * declaration, which releases the VLA; the declaration then makes a new one.
 * A backward `goto` in one block, repeated 100000 times with 1000 bytes each,
 * therefore keeps one address and does not exhaust the shadow stack. Exit
 * code: 1 if an address differs. */
#include <stdint.h>

static int run(int n) {
    uintptr_t at = 0;
    int k = 0;
again:;
    char a[n];
    a[0] = (char)k;
    if (k == 0) at = (uintptr_t)a;
    else if ((uintptr_t)a != at) return 1;
    if (++k < 100000) goto again;
    return 0;
}

int main(void) { return run(1000); }
