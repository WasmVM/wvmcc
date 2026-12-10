/* LANG-6.7.6.3-05 — function declarators (C17 6.7.6.3p1, 6.7.6p5): a function
 * may not return an array or a function, but it may return a pointer to
 * either, and the return type is whatever the full declarator derives:
 *   int (*g(void))[3]    — function returning pointer to array of 3 int
 *   int (*h(void))(int)  — function returning pointer to function
 * The pointee is what every use of the result consults: sizeof, pointer
 * arithmetic, decay of `*g()`, and the callee type of `h()(x)`. The return
 * type used to be rebuilt from the pointer layers alone, so both came out as
 * `int *` (#141): the address was right, the pointee was not, and nothing
 * said so. */

static int rows[2][3] = { { 4, 5, 6 }, { 7, 8, 9 } };

/* Prototype first, so the declaration path is exercised as well as the
 * definition path; both must agree. */
static int (*row(int i))[3];
static int (*row(int i))[3] { return &rows[i]; }

static int (*first(void))[3] { return &rows[0]; }

static int add5(int x) { return x + 5; }
static int (*pick(void))(int) { return add5; }

int main(void) {
    /* `*first()` is the whole array of 3 int, not one int. */
    if (sizeof *first() != 3 * sizeof(int)) return 1;
    if (sizeof first()[0] != 3 * sizeof(int)) return 2;   /* same object */
    if (sizeof first()[0][1] != sizeof(int)) return 3;    /* one element */

    /* Reading through the result was always right; keep it that way. */
    if ((*first())[1] != 5) return 4;
    if (first()[0][2] != 6) return 5;
    if ((*row(1))[0] != 7) return 6;

    /* `*first()` has array type and decays to the address of its first
     * element — it is not a load of that element. */
    if (*first() != &rows[0][0]) return 7;

    /* Arithmetic on the returned pointer moves by whole rows. */
    if (row(0) + 1 != row(1)) return 8;
    if ((char *)(row(0) + 1) - (char *)row(0) != (long)sizeof rows[0]) return 9;
    if ((*(row(0) + 1))[2] != 9) return 10;

    /* The result can initialize a pointer to array without conversion. */
    int (*p)[3] = row(1);
    if ((*p)[1] != 8) return 11;

    /* A returned pointer to function is callable, in both spellings. */
    if (pick()(2) != 7) return 12;
    if ((*pick())(3) != 8) return 13;
    int (*fp)(int) = pick();
    if (fp(4) != 9) return 14;

    return 0;
}
