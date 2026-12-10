/* LANG-6.2.4-07 (#294) — 6.2.4p7: `break` leaves the scope of a VLA declared
 * in the loop or switch body it ends, which releases it. Exit code: the number
 * of the first failed check. */
#include <stdint.h>

static int run(int n) {
    uintptr_t at = 0;
    for (int r = 0; r < 100000; ++r) {
        for (;;) {
            char a[n];
            a[0] = (char)r;
            if (r == 0) at = (uintptr_t)a;
            else if ((uintptr_t)a != at) return 1;
            break;
        }
    }
    for (int r = 0; r < 100000; ++r) {
        switch (r & 1) {
        case 0: {
            char b[n];
            b[0] = 1;
            if ((uintptr_t)b != at) return 2;
            break;
        }
        default:
            ;
            char c[n];
            c[0] = 2;
            if ((uintptr_t)c != at) return 3;
            break;
        }
    }
    return 0;
}

int main(void) { return run(1000); }
