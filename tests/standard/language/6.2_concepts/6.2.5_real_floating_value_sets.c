/* LANG-6.2.5-08 — 6.2.5p10: there are three real floating types (float, double,
 * long double); the value set of float is a subset of double, which is a subset
 * of long double. A nondecreasing width chain witnesses the subset relation.
 * docs/spec.md: wvmcc aliases long double to double (still a valid superset).
 * Verify=exit: a comparison of floating operands is not an integer constant
 * expression (6.6p6), so the exactness checks are arithmetic constant
 * expressions (6.6p8) initializing static-storage ints at translation time,
 * which main checks. */

_Static_assert(sizeof(float) <= sizeof(double), "float value set <= double");
_Static_assert(sizeof(double) <= sizeof(long double), "double value set <= long double");

/* The three types are distinct spellings; values representable in the narrower
 * type remain exactly representable in the wider one. */
static const int ok[] = {
    (double)1.5f == 1.5,       /* float value exact in double */
    (long double)1.5 == 1.5L,  /* double value exact in long double */
};

int main(void) {
    for (int i = 0; i < (int)(sizeof ok / sizeof ok[0]); ++i)
        if (ok[i] != 1) return i + 1;
    return 0;
}
