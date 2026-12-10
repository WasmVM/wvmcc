/* LANG-6.7.5-01, LANG-6.2.8-04 (#205) — an automatic object with an `_Alignas`
 * stricter than its type's alignment, in a frame larger than the default stack
 * reserve. The linked program must size its stack for that frame, including
 * the alignment slack. Exit code bits: 1 the object is misaligned, 2 a value
 * written at either end was not read back. */
#include <stdint.h>

static int big(int k, unsigned *bad)
{
    _Alignas(16) char buf[200000];
    if ((uintptr_t)buf % 16) *bad |= 1;
    buf[0] = (char)k;
    buf[199999] = (char)(k + 1);
    return buf[0] + buf[199999];
}

int main(void)
{
    unsigned bad = 0;
    if (big(1, &bad) != 3) bad |= 2;
    return (int)bad;
}
