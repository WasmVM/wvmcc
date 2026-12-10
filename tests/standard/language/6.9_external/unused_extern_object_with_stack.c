/* LANG-6.9-03 (#220) — an unused `extern` object needs no definition (6.9p5),
 * also in a program whose functions use the shadow stack. Before #220 the link
 * failed here with "undefined reference to 'env.unused_x'": the unused import
 * shifted every global index by one and took over the stack pointer's uses.
 * Verify=exit. */
#include <stdio.h>

extern int unused_x;

static int rec(int n) {
    int a[8];
    for (int i = 0; i < 8; i++) a[i] = n + i;
    return n ? a[7] + rec(n - 1) : a[0];
}

int main(void) {
    int r = rec(10);
    printf("rec=%d\n", r);
    return r == 125 ? 0 : 1;
}
