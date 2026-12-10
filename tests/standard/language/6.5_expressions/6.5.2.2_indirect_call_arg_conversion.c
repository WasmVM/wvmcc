/* LANG-6.5.2.2-12 — when the called function has a prototype, each argument
 * is converted, as if by assignment, to the type of the corresponding
 * parameter (C17 6.5.2.2p7). That holds for a call through a function
 * pointer as much as for a direct call: an int literal reaches a long or
 * double parameter as a long or double, a long reaches an int parameter as an
 * int, a null pointer constant reaches a pointer parameter as a null pointer
 * (#146). A parameter whose type is written as a typedef-name -- a pointer, a
 * function pointer, a struct by value -- takes the type the name stands for,
 * in a call through a pointer as in the callee itself. */

static long twice(long v) { return v * 2; }
static double half(double v) { return v / 2; }
static float quarter(float v) { return v / 4; }
static int inc(int v) { return v + 1; }
static long isnull(long *p) { return p == 0; }

typedef void (*sink)(const char *);
typedef long *LP;
typedef struct Pt { long x, y; } Pt;
static int got;
static long gl = 0x100000007L;
static void put(const char *t) { got = t[0]; }
static int each(int n, sink s) { s("e"); return n; }
static long deref(LP p) { return *p; }
static int keep(const sink s) { s("k"); return 1; }
static int many(sink s, ...) { s("m"); return 1; }
static long sum(Pt p) { return p.x + p.y; }

int main(void)
{
    long (*f)(long) = twice;
    double (*g)(double) = half;
    float (*q)(float) = quarter;
    int (*i)(int) = inc;
    long (*n)(long *) = isnull;
    short sh = 3;
    unsigned char uc = 200;

    /* int → long: the value is not truncated or sign-garbled. */
    if (f(3) != 6) return 1;
    if (f(-3) != -6) return 2;
    if (f(sh) != 6 || f(uc) != 400) return 3;

    /* int → double / float. */
    if (g(3) != 1.5) return 4;
    if (q(2) != 0.5f) return 5;

    /* float → double, double → float. */
    if (g(2.5f) != 1.25) return 6;
    if (q(2.0) != 0.5f) return 7;

    /* long / double → int: converted, not passed as 64 bits. */
    if (i(3L) != 4) return 8;
    if (i(2.9) != 3) return 9;

    /* Null pointer constant → pointer. */
    if (n(0) != 1) return 10;

    /* Typedef-named parameters. */
    int (*e)(int, sink) = each;
    if (e(2, put) != 2 || got != 'e') return 11;
    long (*d)(LP) = deref;
    if (d(&gl) != 0x100000007L) return 12;
    int (*k)(const sink) = keep;
    if (k(put) != 1 || got != 'k') return 13;
    int (*m)(sink, ...) = many;
    if (m(put, 1, 2) != 1 || got != 'm') return 14;
    long (*u)(Pt) = sum;
    Pt pt = {3, 4};
    if (u(pt) != 7) return 15;

    return 0;
}
