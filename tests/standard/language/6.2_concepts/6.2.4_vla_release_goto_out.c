/* LANG-6.2.4-07 (#294) — 6.2.4p7: a `goto` out of the block that declares a
 * VLA leaves its scope, which releases it; forward to a label after the block
 * and backward to a label before it. Exit code: the number of the first failed
 * check. */
#include <stdint.h>

static int run(int n) {
    uintptr_t at = 0;
    for (int k = 0; k < 100000; ++k) {
        {
            char a[n];
            a[0] = (char)k;
            if (k == 0) at = (uintptr_t)a;
            else if ((uintptr_t)a != at) return 1;
            if (k >= 0) goto next;
            a[1] = 0;
        }
    next:;
    }
    int k = 0;
top:
    if (++k < 100000) {
        char b[n];
        b[0] = (char)k;
        if ((uintptr_t)b != at) return 2;
        goto top;
    }
    return 0;
}

int main(void) { return run(1000); }
