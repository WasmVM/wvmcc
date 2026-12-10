/* LANG-6.2.4-07 (#294) — 6.2.4p7: leaving two nested blocks that each
 * declare a VLA, with one `break`, releases both. Exit code: the number of the
 * first failed check. */
#include <stdint.h>

static int run(int n, int m) {
    uintptr_t at = 0, bt = 0;
    for (int r = 0; r < 100000; ++r) {
        for (;;) {
            char a[n];
            a[0] = 1;
            {
                char b[m];
                b[0] = 2;
                if (r == 0) { at = (uintptr_t)a; bt = (uintptr_t)b; }
                else if ((uintptr_t)a != at) return 1;
                else if ((uintptr_t)b != bt) return 2;
                break;
            }
        }
    }
    return 0;
}

int main(void) { return run(600, 400); }
