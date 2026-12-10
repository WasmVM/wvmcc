/* LANG-6.2.4-07 (#294) — 6.2.4p7: each iteration of a loop leaves the body
 * block, so a VLA declared in the body is released every iteration: its
 * address is the same in every iteration, and 100000 iterations of 1000 bytes
 * (far more than the shadow stack) run without exhausting it. Exit code: 1 if
 * an address differs. */
#include <stdint.h>

static int run(int n) {
    uintptr_t at = 0;
    for (int k = 0; k < 100000; ++k) {
        char buf[n];
        buf[0] = (char)k;
        buf[n - 1] = (char)k;
        if (k == 0) at = (uintptr_t)buf;
        else if ((uintptr_t)buf != at) return 1;
    }
    return 0;
}

int main(void) { return run(1000); }
