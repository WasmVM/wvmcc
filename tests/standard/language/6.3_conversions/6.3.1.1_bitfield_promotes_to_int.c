/* #325 — 6.3.1.1p2: an `unsigned int` bit-field narrower than int promotes to
 * int, because int represents all of its values. Compared with a negative
 * int, or used in arithmetic, it is therefore signed. wvmcc treated it as
 * `unsigned int`, so `s.f > -1` was 0. A full-width field stays unsigned.
 * Verify=exit: returns 0 on success, distinct non-zero on the first failed
 * check. The sources are volatile so nothing can be folded at compile time. */

struct S {
    unsigned f : 3;
    unsigned g : 31;
    unsigned w : 32;
};

volatile int one = 1, six = 6;

int main(void) {
    struct S s, *p = &s;
    s.f = one;
    s.g = one;
    s.w = one;

    /* The rows reported in #325. */
    if (!(s.f > -1)) return 1;
    if (!((s.f + -2) < 0)) return 2;
    s.f = six;
    if (!((s.f / -2) == -3)) return 3;
    s.f = one;

    /* Through a pointer, and a 31-bit field (still narrower than int). */
    if (!(p->f > -1)) return 4;
    if (!(s.g > -1)) return 5;

    /* Unary minus and a shift take the promoted (int) type. */
    if (!(-s.f < 0)) return 6;
    if (!(((s.f >> 1) - 1) < 0)) return 7;

    /* A 32-bit field is not narrower than int: it stays unsigned int. */
    if (s.w > -1) return 8;

    /* `?:` with a promoted bit-field arm and an int arm has type int
     * (6.5.15p5); with an unsigned int arm it is unsigned. */
    if (!((one ? s.f : -1) > -1)) return 9;
    if (!((one ? -1 : s.f) < 0)) return 10;
    if ((one ? s.f : 0u) > -1) return 11;

    return 0;
}
