/* LANG-6.2.4-07 (#294) — 6.2.4p7: returning from a function leaves the scope
 * of its VLAs, which releases them, including in a function whose only object
 * in memory is the VLA and from inside a nested block and loop. Each call
 * therefore gets the same address. Exit code: the number of the first failed
 * check. */
#include <stdint.h>

static uintptr_t only_vla(int n) {
    int a[n];
    a[n - 1] = n;
    return (uintptr_t)a;
}

static uintptr_t nested(int n) {
    for (int i = 0; i < 2; ++i) {
        char b[n];
        b[0] = 1;
        if (i == 1) return (uintptr_t)b;
    }
    return 0;
}

int main(void) {
    uintptr_t a0 = only_vla(250), b0 = nested(1000);
    for (int k = 0; k < 100000; ++k) {
        if (only_vla(250) != a0) return 1;
        if (nested(1000) != b0) return 2;
    }
    return 0;
}
