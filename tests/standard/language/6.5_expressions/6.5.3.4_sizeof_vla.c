/* LANG-6.5.3.4-04 (#293) — 6.5.3.4p2: when the operand of `sizeof` has a VLA
 * type it is evaluated, and the result is its run-time size; an operand of
 * any other type is not evaluated. `sizeof` of a VLA object gives the size
 * fixed at its declaration. `_Alignof` of a VLA type name is the element's
 * alignment (6.5.3.4p3). Exit code: the number of the first failed check. */
#include <stddef.h>

int main(void) {
    int n = 7;
    double a[n];
    if (sizeof a != 7 * sizeof(double)) return 1;
    if (sizeof(a) != 7 * sizeof(double)) return 2;
    if (sizeof a / sizeof a[0] != 7) return 3;
    if (sizeof(int[n]) != 7 * sizeof(int)) return 4;
    if (sizeof(int[n][4]) != 28 * sizeof(int)) return 5;

    size_t s = sizeof(double[n++]);
    if (s != 7 * sizeof(double) || n != 8) return 6;
    size_t t = sizeof(sizeof(int[n++]));
    if (t != sizeof(size_t) || n != 8) return 7;

    int b[sizeof a / sizeof a[0]];
    if (sizeof b != sizeof(int) * 7) return 8;

    if (_Alignof(double[n]) != _Alignof(double)) return 9;
    if (n != 8) return 10;
    return 0;
}
