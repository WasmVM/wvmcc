/*
 * 6.3.1.2p1: when any scalar value is converted to _Bool, the result is 0
 * if the value compares equal to 0; otherwise, the result is 1. #233: in an
 * implicit conversion (initialization, assignment, compound assignment,
 * argument, return, bit-field, initializer list, compound literal) wvmcc
 * truncated the value to an integer first, so 0.5 became 0 and
 * 0x100000000 became 0, and in some places an integer 2 was kept as 2.
 * An explicit cast was right and is a control here.
 *
 * Every value is compared with a constant. A _Bool object is read through
 * `(int)` so its stored value itself is checked (2 would read back 2).
 */

volatile double vd = 0.5;
volatile float vf = 0.25f;
volatile long double vl = 0.5L;
volatile double vn = -0.5;
volatile double vz = -0.0;
volatile double vsmall = 1e-300;
volatile long long vw = 0x100000000LL;
volatile unsigned long long vu = 0x8000000000000000ULL;
volatile int vi = 2;
int obj;
int *volatile vp = &obj;

struct BF { _Bool b : 1; };
struct M { _Bool b; };

/* the callee returns its parameter's own value, not through a _Bool return */
static int arg(_Bool b) { return (int)b; }
typedef int (*argfp)(_Bool);
static int argv_named(_Bool b, ...) { return (int)b; }
static _Bool ret_d(double x) { return x; }
static _Bool ret_w(long long x) { return x; }
static _Bool ret_p(int *x) { return x; }

#define EXPECT(n, v, want) do { if ((int)(v) != (want)) return (n); } while (0)

int main(void) {
    /* initialization of a local, constant values */
    _Bool c1 = 0.5, c2 = 0.25f, c3 = 0.5L, c4 = -0.5, c5 = -0.0,
          c6 = 0x100000000LL, c7 = 0x8000000000000000ULL, c8 = 2, c9 = 1e-300;
    EXPECT(1, c1, 1); EXPECT(2, c2, 1); EXPECT(3, c3, 1); EXPECT(4, c4, 1);
    EXPECT(5, c5, 0); EXPECT(6, c6, 1); EXPECT(7, c7, 1); EXPECT(8, c8, 1);
    EXPECT(9, c9, 1);

    /* initialization of a local, values computed at run time */
    _Bool r1 = vd, r2 = vf, r3 = vl, r4 = vn, r5 = vz, r6 = vw, r7 = vu,
          r8 = vp, r9 = vi, r10 = vsmall;
    EXPECT(11, r1, 1); EXPECT(12, r2, 1); EXPECT(13, r3, 1); EXPECT(14, r4, 1);
    EXPECT(15, r5, 0); EXPECT(16, r6, 1); EXPECT(17, r7, 1); EXPECT(18, r8, 1);
    EXPECT(19, r9, 1); EXPECT(20, r10, 1);

    /* initialization of a local whose address is taken */
    _Bool a1 = vd, a2 = vw, a3 = vi;
    _Bool *pa1 = &a1, *pa2 = &a2, *pa3 = &a3;
    EXPECT(21, *pa1, 1); EXPECT(22, *pa2, 1); EXPECT(23, *pa3, 1);

    /* assignment */
    _Bool x;
    x = vd; EXPECT(31, x, 1);
    x = vw; EXPECT(32, x, 1);
    x = vf; EXPECT(33, x, 1);
    x = vz; EXPECT(34, x, 0);
    x = vp; EXPECT(35, x, 1);
    x = vi; EXPECT(36, x, 1);
    _Bool *px = &x;
    *px = vd; EXPECT(37, *px, 1);
    *px = vw; EXPECT(38, *px, 1);

    /* compound assignment */
    _Bool y = 0; y += vd; EXPECT(41, y, 1);
    y = 0; y += vw; EXPECT(42, y, 1);
    y = 1; y *= vd; EXPECT(43, y, 1);
    y = 1; y *= vz; EXPECT(44, y, 0);

    /* argument: direct, through a pointer, a variadic function's named one */
    EXPECT(51, arg(vd), 1); EXPECT(52, arg(vw), 1); EXPECT(53, arg(vn), 1);
    EXPECT(54, arg(vz), 0); EXPECT(55, arg(vi), 1); EXPECT(56, arg(0.5), 1);
    argfp fa = arg;
    EXPECT(57, fa(vd), 1); EXPECT(58, fa(vw), 1);
    EXPECT(59, argv_named(vd, 7), 1);

    /* return */
    EXPECT(61, ret_d(vd), 1); EXPECT(62, ret_d(vz), 0);
    EXPECT(63, ret_w(vw), 1); EXPECT(64, ret_p(vp), 1);

    /* bit-field: assignment and initializer list */
    struct BF bf; bf.b = vd; EXPECT(71, bf.b, 1);
    bf.b = vw; EXPECT(72, bf.b, 1);
    bf.b = vz; EXPECT(73, bf.b, 0);
    struct BF bfi = { vd }; EXPECT(74, bfi.b, 1);

    /* initializer lists and a compound literal */
    struct M m1 = { vd }; EXPECT(81, m1.b, 1);
    struct M m2 = { 0.5 }; EXPECT(82, m2.b, 1);
    struct M m3 = { vi }; EXPECT(83, m3.b, 1);
    _Bool arr[3] = { vd, 0x100000000LL, vi };
    EXPECT(84, arr[0], 1); EXPECT(85, arr[1], 1); EXPECT(86, arr[2], 1);
    _Bool *cl = &(_Bool){ vi }; EXPECT(87, *cl, 1);
    _Bool *cl2 = &(_Bool){ vd }; EXPECT(88, *cl2, 1);

    /* controls: explicit casts */
    EXPECT(91, (_Bool)vd, 1); EXPECT(92, (_Bool)vw, 1);
    EXPECT(93, (_Bool)0.5, 1); EXPECT(94, (_Bool)vz, 0);
    EXPECT(95, (_Bool)vi, 1);
    return 0;
}
