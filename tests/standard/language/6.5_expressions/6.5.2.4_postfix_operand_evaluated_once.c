/* LANG-6.5.2.4-03 — The operand of postfix `++`/`--` is evaluated once
 * (ISO C17 6.5.2.4p2: the result is the value of the operand, and "as a side
 * effect" the object is updated — one operand, one object).
 *
 * Regression guard for #124. `E++` was lowered as "load E; E = E + 1", which
 * names E three times, and nothing had evaluated E's address subexpression
 * away first. So `a[f()]++` called `f` three times, and when the calls did not
 * agree the three uses reached three different objects:
 *
 *     a = {10, 20, 30, 40};  a[next()]++;   =>  {10, 20, 21, 40}
 *
 * — it read a[1], added one, and stored into a[2], leaving a[0] untouched. No
 * diagnostic and no trap; with a side-effect-free subscript the value came out
 * right and only the wasted work showed. Compound assignment already cached
 * the address once (LANG-6.5.16.2-01 guards that); `++`/`--` did not. */

static int calls;
static int zero(void)  { ++calls; return 0; }

static int seq;
static int next(void)  { return seq++; }   /* 0, 1, 2, … */

struct S { long m; };

static long a[4];
static struct S sarr[2];

int main(void)
{
    long heap[2];
    long *p = heap;
    long v;

    /* Subscript, through an array and through a pointer. */
    calls = 0; a[0] = 5;
    a[zero()]++;
    if (calls != 1 || a[0] != 6) return 1;

    calls = 0; a[0] = 5;
    a[zero()]--;
    if (calls != 1 || a[0] != 4) return 2;

    calls = 0; p[0] = 5;
    p[zero()]++;
    if (calls != 1 || p[0] != 6) return 3;

    /* Dereference of a computed pointer. */
    calls = 0; p[0] = 5;
    (*(p + zero()))++;
    if (calls != 1 || p[0] != 6) return 4;

    /* Member of a computed element — the operand is a member access, so the
     * containing object's address is what must be computed once. */
    calls = 0; sarr[0].m = 5;
    sarr[zero()].m++;
    if (calls != 1 || sarr[0].m != 6) return 5;

    /* The yielded value is still the old one, and the operand still evaluates
     * once when the result is used. */
    calls = 0; a[0] = 5;
    v = a[zero()]++;
    if (calls != 1 || v != 5 || a[0] != 6) return 6;

    /* Disagreeing evaluations: with one evaluation only a[0] can change. */
    seq = 0; a[0] = 10; a[1] = 20; a[2] = 30; a[3] = 40;
    a[next()]++;
    if (a[0] != 11 || a[1] != 20 || a[2] != 30 || a[3] != 40) return 7;
    if (seq != 1) return 8;

    return 0;
}
