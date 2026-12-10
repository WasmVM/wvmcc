/* LANG-6.5.2.2-01 (#296) — a call whose called expression is a cast to a
 * pointer to function (6.5.2.2p1, 6.5.4): the cast's type, with its
 * parameters, is the type the call goes through. Until #296 each row failed to
 * compile with "indirect call: unable to determine callee type". Exit code:
 * the number of the first failed row. */

static int k1(int n) { return n; }
static int k2(int n, int *p) { return p[n]; }
static int k3(int n, double d) { return n + (int)d; }
static long k4(long n) { return n * 2; }
static long (*pk(void))(long) { return k4; }

int main(void) {
    void *v1 = (void *)k1, *v2 = (void *)k2, *v3 = (void *)k3;
    int b[3] = {0, 1, 2};
    if (((int (*)(int))v1)(2) != 2) return 1;                 /* s1i */
    if (((int (*)(int, int *))v2)(2, b) != 2) return 2;       /* s1h */
    if (((int (*)(int, double))v3)(2, 3.0) != 5) return 3;    /* s1o */
    if ((int)((long (*)(long))pk())(4)                        /* s1p */
        + (int)sizeof((int (*)(int))0) != 16) return 4;
    return 0;
}
