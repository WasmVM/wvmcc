/* LANG-6.5.2.2-01 — arguments are evaluated and each parameter receives its
 * argument's value (6.5.2.2p4). Verify=exit; returns 0 on pass. */
static int evals;
static int side(int v) { evals++; return v; }
static int sum3(int a, int b, int c) { return a + b + c; }
/* A parameter of struct type is no different: it receives the argument's
 * *value*, so the callee works on a copy and assigning to it cannot be seen by
 * the caller. wvmcc passes the address, which makes the copy the caller's job
 * (#135) — before that, a struct argument arrived as its own first member, and
 * where the struct lived decided whether even reading it worked. */
struct P { long x, y; };
struct Odd { char a; int b; char c; };   /* size is not a multiple of 8 */
union U { long n; char c[8]; };

static struct P g_p = { 5, 6 };
static union U g_u;

static long sum2(struct P p)   { return p.x * 10 + p.y; }
static long sum_odd(struct Odd o) { return o.a * 100 + o.b * 10 + o.c; }
static long un(union U u)      { return u.n; }
static long clobber(struct P p) { p.x = 99; return p.x * 10 + p.y; }
static long two(struct P a, struct P b) { return a.x * 1000 + b.y; }
/* forwards its own parameter, then reads it back: the callee it called must
 * not have written through to this frame's copy either. */
static long forward(struct P p) { long r = clobber(p); return r + p.x; }
static struct P make(void) { struct P s; s.x = 2; s.y = 3; return s; }
static long via_ptr(struct P *ps) { return sum2(*ps); }

int main(void) {
    evals = 0;
    if (sum3(side(1), side(2), side(3)) != 6) return 1;
    if (evals != 3) return 2; /* every argument expression was evaluated */

    /* A struct argument, from each place one can live. */
    if (sum2(g_p) != 56) return 3;                  /* file scope   */
    { struct P l = { 7, 8 };
      if (sum2(l) != 78) return 4; }                /* shadow stack */
    if (via_ptr(&g_p) != 56) return 5;              /* through a pointer */
    if (sum2(make()) != 23) return 6;               /* a returned struct */

    /* Widths that are not one clean word. */
    { struct Odd o; o.a = 1; o.b = 2; o.c = 3;
      if (sum_odd(o) != 123) return 7; }
    g_u.n = 42;
    if (un(g_u) != 42) return 8;                    /* union */

    /* More than one struct argument at a time. */
    { struct P l = { 1, 2 };
      if (two(g_p, l) != 5002) return 9; }

    /* The callee gets a copy: assigning to the parameter is invisible here. */
    if (clobber(g_p) != 996) return 10;
    if (g_p.x != 5 || g_p.y != 6) return 11;
    { struct P l = { 3, 4 };
      if (clobber(l) != 994) return 12;
      if (l.x != 3) return 13; }

    /* And that holds one call deeper, where the argument is itself a
     * parameter being passed on. */
    if (forward(g_p) != 996 + 5) return 14;
    if (g_p.x != 5) return 15;

    return 0;
}
