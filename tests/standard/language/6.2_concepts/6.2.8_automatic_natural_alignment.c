/* LANG-6.2.8-01/-02 (#180) — 6.2.8p1: an object of a complete type is
 * allocated at an address that is a multiple of the type's alignment; 6.2.8p2:
 * fundamental alignments hold for every storage duration, automatic included.
 * Each call level shifts the frame by an odd number of bytes (`pad`, `extra`),
 * so an unaligned frame pointer shows up at some depth. Exit code bits: 1 the
 * `double`, 2 the `long long`, 4 the `int` was misaligned at some depth. */
#include <stdint.h>

static unsigned bad = 0;

static void leaf(int depth)
{
    char pad = (char)depth;
    double d = 1.5;
    long long ll = 2;
    int i = 3;
    if ((uintptr_t)&d % _Alignof(double)) bad |= 1;
    if ((uintptr_t)&ll % _Alignof(long long)) bad |= 2;
    if ((uintptr_t)&i % _Alignof(int)) bad |= 4;
    if (depth > 0) {
        char extra[3] = { pad, pad, pad };
        (void)extra;
        leaf(depth - 1);
    }
}

int main(void)
{
    leaf(3);
    return (int)bad;
}
