/* LANG-6.5.2.2-11 — the value of a call through a function pointer has the
 * type the pointed-to function returns (C17 6.5.2.2p5), so a 64-bit integer,
 * a pointer, a floating type or a narrow integer comes through as itself
 * wherever the value is used: returned, stored, initialized from, converted,
 * and as a sizeof operand (#128). */

typedef unsigned long ulong_t;

static unsigned long ret_ulong(int n) { return 0x100000000UL + (unsigned long)n; }
static long ret_long(int n) { return -0x100000000L - n; }
static double ret_double(int n) { return n / 4.0; }
static float ret_float(int n) { return n / 8.0f; }
static unsigned char ret_uchar(int n) { return (unsigned char)(250 + n); }
static int gi = 41;
static int *ret_ptr(int n) { return n ? &gi : (int *)0; }

typedef unsigned long (*UF)(int);
typedef long (*LF)(int);
typedef double (*DF)(int);
typedef float (*FF)(int);
typedef unsigned char (*CF)(int);
typedef int *(*PF)(int);

/* Returned straight from the call: the issue's shape. */
static ulong_t via_return(UF f) { return f(4); }
static double via_return_d(DF f) { return f(1); }
static int *via_return_p(PF f) { return f(1); }

struct Pt { long x, y; };
union Uv { long l; char c[8]; };
struct Wide { char s[24]; long z; };
struct PtOps { struct Pt (*mk)(int n); };
static int pt_calls;
static struct Pt make_pt(int n) { struct Pt r = { n, n + 1 }; pt_calls++; return r; }
static union Uv make_uv(int n) { union Uv u; u.l = n; return u; }
static struct Wide make_wide(int n) { struct Wide w; w.s[0] = (char)n; w.s[23] = 7; w.z = n * 2; return w; }
static long sum_pt(struct Pt p) { return p.x + p.y; }
static struct Pt relay_pt(struct Pt (*f)(int n)) { return f(3); }

int main(void)
{
    UF uf = ret_ulong;
    LF lf = ret_long;
    DF df = ret_double;
    FF ff = ret_float;
    CF cf = ret_uchar;
    PF pf = ret_ptr;

    /* The type is the pointee's return type. */
    if (sizeof uf(0) != sizeof(unsigned long)) return 1;
    if (sizeof df(0) != sizeof(double)) return 2;
    if (sizeof ff(0) != sizeof(float)) return 3;
    if (sizeof pf(0) != sizeof(int *)) return 4;
    if (sizeof cf(0) != sizeof(unsigned char)) return 5;

    /* Returned from the enclosing function. */
    if (via_return(uf) != 0x100000004UL) return 6;
    if (via_return_d(df) != 0.25) return 7;
    if (via_return_p(pf) != &gi || *via_return_p(pf) != 41) return 8;

    /* Initialization and assignment. */
    unsigned long u = uf(1);
    if (u != 0x100000001UL) return 9;
    long l = 0;
    l = lf(2);
    if (l != -0x100000002L) return 10;
    double d = df(2);
    if (d != 0.5) return 11;
    float fl = ff(4);
    if (fl != 0.5f) return 12;
    int *p = pf(1);
    if (p != &gi) return 13;
    p = pf(0);
    if (p != (int *)0) return 14;

    /* As an operand: the 64-bit value is not truncated to 32 bits, and the
     * floating value takes part in floating arithmetic. */
    if ((uf(3) >> 32) != 1) return 15;
    if (uf(3) + 1 != 0x100000004UL) return 16;
    if (df(2) * 4 != 2.0) return 17;
    if (df(1) < 0.2 || df(1) > 0.3) return 18;

    /* A narrow return promotes to int and keeps its unsigned value. */
    if (cf(3) != 253 || cf(3) + 10 != 263) return 19;

    /* Through a pointer stored in an aggregate and through an array of
     * pointers. */
    struct { UF fn; } s = {ret_ulong};
    if (s.fn(5) != 0x100000005UL) return 20;
    DF arr[2] = {ret_double, ret_double};
    if (arr[1](8) != 2.0) return 21;

    /* A const-qualified pointer object calls the same way. */
    UF const cuf = ret_ulong;
    const DF cdf = ret_double;
    if (sizeof cuf(0) != sizeof(unsigned long)) return 22;
    if (cuf(6) != 0x100000006UL || cdf(4) != 1.0) return 23;

    /* The discarded form still works. */
    uf(9);
    df(9);


    /* A struct or union result comes through the same hidden-buffer ABI the
     * callee was compiled with: the caller passes the buffer first and the
     * call has no Wasm result. Through a pointer the call used to get no
     * buffer and ask for the struct as an i64 result instead, which never
     * matched the callee and failed the call_indirect type check (#147). */
    struct Pt (*mk)(int n) = make_pt;
    struct Pt pt = mk(5);                          /* initializer          */
    if (pt.x != 5 || pt.y != 6) return 24;
    pt = mk(2);                                    /* assignment           */
    if (pt.x != 2 || pt.y != 3) return 25;
    if (mk(7).y != 8) return 26;                   /* member off the call  */
    if ((*mk)(1).x != 1) return 27;                /* explicit deref       */
    pt_calls = 0;
    mk(3);                                         /* discarded result     */
    if (pt_calls != 1) return 28;
    if (sum_pt(mk(4)) != 9) return 29;             /* passed on by value   */
    if (sizeof mk(0) != sizeof(struct Pt)) return 30;
    union Uv (*mku)(int n) = make_uv;
    union Uv uv = mku(65);
    if (uv.l != 65 || uv.c[0] != 65) return 31;    /* a union, likewise    */
    struct Wide (*mkw)(int n) = make_wide;         /* wider than two words */
    struct Wide w = mkw(9);
    if (w.s[0] != 9 || w.s[23] != 7 || w.z != 18) return 32;
    struct PtOps ops = { make_pt };
    if (ops.mk(4).y != 5) return 33;               /* through a member     */
    struct Pt (*mktbl[2])(int n) = { make_pt, make_pt };
    if (mktbl[1](6).x != 6) return 34;             /* through an element   */
    if (relay_pt(make_pt).y != 4) return 35;       /* returned again       */

    return 0;
}
