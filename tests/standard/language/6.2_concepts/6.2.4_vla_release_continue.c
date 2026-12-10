/* LANG-6.2.4-07 (#294) — 6.2.4p7: `continue` leaves the loop body, and with
 * it the scope of a VLA declared there, which releases it; in a `for`, a
 * `while` and a `do`. Exit code: the number of the first failed check. */
#include <stdint.h>

static int run(int n) {
    uintptr_t at = 0;
    for (int k = 0; k < 100000; ++k) {
        char a[n];
        a[0] = (char)k;
        if (k == 0) at = (uintptr_t)a;
        else if ((uintptr_t)a != at) return 1;
        if (k >= 0) continue;
        a[1] = 0;
    }
    int k = 0;
    while (k < 100000) {
        char b[n];
        b[0] = (char)k;
        if ((uintptr_t)b != at) return 2;
        ++k;
        if (k > 0) continue;
        b[1] = 0;
    }
    k = 0;
    do {
        char c[n];
        c[0] = (char)k;
        if ((uintptr_t)c != at) return 3;
        if (++k > 0) continue;
        c[1] = 0;
    } while (k < 100000);
    return 0;
}

int main(void) { return run(1000); }
