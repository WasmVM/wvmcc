/* LANG-6.7.6.3-06 — in a parameter type list the identifiers are optional
 * (C17 6.7.6.3p5, p6): a parameter declared without a name has exactly the
 * type its specifiers say, so a function type written with unnamed
 * parameters — the usual way to spell a function pointer — carries those
 * types through every declaration form and calls the callee with the right
 * signature (#146). */

struct P {
    long x;
    long y;
};

static long twice(long v) { return v * 2; }
static double half(double v) { return v / 2; }
static float quarter(float v) { return v / 4; }
static unsigned long high(unsigned long v) { return v >> 32; }
static long add(long a, int b) { return a + b; }
static long sum(struct P p) { return p.x + p.y; }
static long deref(long *p) { return *p; }
static int inc(int v) { return v + 1; }

typedef long (*TwiceFn)(long);
typedef long (*SumFn)(struct P);

static long (*gtwice)(long) = twice;

/* A typedef-named return type takes a different path through the type
 * builder; the unnamed parameter must keep its type there as well. */
typedef struct P *PP;
static struct P pa = {1, 2};
static struct P pb = {3, 4};
static PP pick(long which) { return which ? &pb : &pa; }

/* The pointer itself as an unnamed-parameter parameter. */
static long apply(long (*)(long), long);
static long apply(long (*f)(long), long v) { return f(v); }

int main(void)
{
    long (*f)(long) = twice;
    double (*g)(double) = half;
    float (*q)(float) = quarter;
    unsigned long (*h)(unsigned long) = high;
    long (*a)(long, int) = add;
    long (*a2)(long, int b) = add;   /* one named, one not */
    long (*s)(struct P) = sum;
    long (*d)(long *) = deref;
    int (*i)(int) = inc;
    TwiceFn tf = twice;
    SumFn sf = sum;
    struct P p = {4, 5};
    long v = 9;

    if (f(3L) != 6) return 1;
    if (g(3.0) != 1.5) return 2;
    if (q(2.0f) != 0.5f) return 3;
    if (h(0x300000000UL) != 3) return 4;
    if (a(0x100000000L, 4) != 0x100000004L) return 5;
    if (a2(0x100000000L, 4) != 0x100000004L) return 6;
    if (s(p) != 9) return 7;
    if (d(&v) != 9) return 8;
    if (i(3) != 4) return 9;
    if (tf(5L) != 10) return 10;
    if (sf(p) != 9) return 11;
    if (gtwice(7L) != 14) return 12;
    if (apply(twice, 8L) != 16) return 13;
    PP (*pk)(long) = pick;
    if (pk(0x100000000L)->x != 3 || pk(0L)->y != 2) return 14;

    return 0;
}
