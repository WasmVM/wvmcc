/* LANG-6.2.4-07 (#294) — 6.2.4p7: a VLA's lifetime ends when execution
 * leaves the scope of its declaration. Leaving a block by falling off its end
 * releases the VLA: the next block's VLA of the same size gets the same
 * address, and so does a VLA declared in the first clause of a `for` once
 * that statement has finished, or after the last case label of a `switch`
 * once its body has run to the end. Exit code: the number of the first failed
 * check. */
#include <stdint.h>

static uintptr_t first, second, third, fourth;

static int run(int n) {
    {
        char a[n];
        a[0] = 1;
        first = (uintptr_t)a;
    }
    {
        char b[n];
        b[0] = 2;
        second = (uintptr_t)b;
    }
    for (int i = 0, c[n]; i < 1; ++i) c[i] = i;
    {
        char d[n];
        d[0] = 3;
        third = (uintptr_t)d;
    }
    switch (n & 1) {
    default:
        ;
        char e[n];
        e[0] = 4;
    }
    {
        char f[n];
        f[0] = 5;
        fourth = (uintptr_t)f;
    }
    if (first != second) return 1;
    if (first != third) return 2;
    if (first != fourth) return 3;
    return 0;
}

int main(void) { return run(1000); }
