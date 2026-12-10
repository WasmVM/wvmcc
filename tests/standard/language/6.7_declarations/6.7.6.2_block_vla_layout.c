/* LANG-6.7.6.2-03 (#294) — VLAs live on the shadow stack: two live VLAs and a
 * called function's frame and VLAs do not overlap, and each VLA is aligned for
 * its element type (6.2.8p1), including an over-aligned element and an
 * `_Alignas` on the declaration (6.7.5). Exit code: the number of the first
 * failed check. */
#include <stdint.h>

struct D { char c; double d; };
struct O { _Alignas(32) char c; };

static int callee(int n) {
    char x[n];
    int y[3];
    for (int i = 0; i < n; ++i) x[i] = (char)0x5a;
    for (int i = 0; i < 3; ++i) y[i] = -1;
    return x[n - 1] + y[2];
}

int main(void) {
    int n1 = 13, n2 = 9;
    char a[n1];
    double b[n2];
    for (int i = 0; i < n1; ++i) a[i] = (char)i;
    for (int i = 0; i < n2; ++i) b[i] = i * 1.5;
    if (callee(50) != 0x5a - 1) return 1;
    for (int i = 0; i < n1; ++i) if (a[i] != (char)i) return 2;
    for (int i = 0; i < n2; ++i) if (b[i] != i * 1.5) return 3;

    char odd[n1];
    long l[n2];
    char odd2[n1];
    struct D d[n2];
    char odd3[n1];
    struct O o[n2];
    char odd4[n1];
    _Alignas(64) char big[n1];
    odd[0] = odd2[0] = odd3[0] = odd4[0] = 0;
    if ((uintptr_t)b % _Alignof(double)) return 4;
    if ((uintptr_t)l % _Alignof(long)) return 5;
    if ((uintptr_t)d % _Alignof(struct D)) return 6;
    if ((uintptr_t)o % 32) return 7;
    if ((uintptr_t)big % 64) return 8;
    o[n2 - 1].c = 1;
    big[n1 - 1] = 2;
    if (o[n2 - 1].c != 1 || big[n1 - 1] != 2) return 9;
    return 0;
}
