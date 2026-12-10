/* LANG-6.5.3.1-03 — The operand of prefix `++`/`--` is evaluated once
 * (ISO C17 6.5.3.1p2: `++E` is equivalent to `E += 1`, and 6.5.16.2p3 requires
 * the lvalue of a compound assignment to be evaluated only once).
 *
 * Regression guard for #124; the companion postfix row (LANG-6.5.2.4-03)
 * carries the mechanism. The prefix form named its operand twice rather than
 * three times, so `++a[f()]` called `f` twice and read one element while
 * writing another. `E += 1` — the very form the standard defines `++E` by —
 * was already correct, which is what made the discrepancy visible. */

static int calls;
static int zero(void) { ++calls; return 0; }

static int seq;
static int next(void) { return seq++; }   /* 0, 1, 2, … */

struct S { long m; };

static long a[4];
static struct S sarr[2];

int main(void)
{
    long heap[2];
    long *p = heap;
    long v;

    calls = 0; a[0] = 5;
    ++a[zero()];
    if (calls != 1 || a[0] != 6) return 1;

    calls = 0; a[0] = 5;
    --a[zero()];
    if (calls != 1 || a[0] != 4) return 2;

    calls = 0; p[0] = 5;
    ++p[zero()];
    if (calls != 1 || p[0] != 6) return 3;

    calls = 0; p[0] = 5;
    ++(*(p + zero()));
    if (calls != 1 || p[0] != 6) return 4;

    calls = 0; sarr[0].m = 5;
    ++sarr[zero()].m;
    if (calls != 1 || sarr[0].m != 6) return 5;

    /* Yields the new value. */
    calls = 0; a[0] = 5;
    v = ++a[zero()];
    if (calls != 1 || v != 6 || a[0] != 6) return 6;

    /* `++E` and `E += 1` must agree, including on how often E is evaluated. */
    seq = 0; a[0] = 10; a[1] = 20; a[2] = 30; a[3] = 40;
    ++a[next()];
    if (a[0] != 11 || a[1] != 20 || a[2] != 30 || a[3] != 40) return 7;
    if (seq != 1) return 8;

    seq = 0; a[0] = 10; a[1] = 20; a[2] = 30; a[3] = 40;
    a[next()] += 1;
    if (a[0] != 11 || a[1] != 20 || a[2] != 30 || a[3] != 40) return 9;
    if (seq != 1) return 10;

    return 0;
}
