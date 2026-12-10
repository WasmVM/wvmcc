/* LANG-6.8.6.1-05 and LANG-6.8.4.2-06 controls (#297): jumps that stay inside
 * or leave the scope of a VLA, or that land before its declaration, do not
 * enter it (6.8.6.1p1, 6.8.4.2p2) and are still accepted. Each path sets its
 * bit in `ran`; main returns 0 only when every path ran and returned what it
 * should, so a path that silently stopped running fails the test. */

static unsigned ran = 0;

/* goto out of a VLA's scope */
static int goto_out(int n)
{
    { int a[n]; a[0] = 7; if (a[0] == 7) goto out; return 1; }
out:
    ran |= 1u;
    return 0;
}

/* backward goto to a label before the declaration, three times */
static int backward_before_decl(int n)
{
    int i = 0;
    { L: ; int a[n]; a[0] = i++; if (a[0] < 2) goto L; }
    ran |= 2u;
    return i == 3 ? 0 : 2;
}

/* backward goto that stays inside the scope */
static int backward_within(int n)
{
    int a[n], k = 0;
    a[0] = 0;
M:  a[0] += 1;
    if (++k < 4) goto M;
    ran |= 4u;
    return a[0] == 4 ? 0 : 3;
}

/* goto into a nested block while the same VLA is in scope at both ends */
static int into_block_same_scope(int n)
{
    int a[n];
    a[0] = 1;
    goto N;
    a[0] = 99;
    { N: a[0] += 1; }
    ran |= 8u;
    return a[0] == 2 ? 0 : 4;
}

/* switch inside a VLA's scope; a case whose block declares its own VLA after
 * the label; a case before a VLA declared in the switch body */
static int switch_cases(int n, int x)
{
    int a[n];
    a[0] = 10;
    switch (x) {
    case 0: { int b[n]; b[0] = 20; return b[0] + a[0]; }
    default: return a[0];
    case 1: x += 5; int c[n]; c[0] = x; return c[0] + a[0];
    }
}

int main(void)
{
    int bad = 0;
    bad |= goto_out(3);
    bad |= backward_before_decl(3);
    bad |= backward_within(3);
    bad |= into_block_same_scope(3);
    if (switch_cases(3, 0) == 30) ran |= 16u; else bad |= 5;
    if (switch_cases(3, 1) == 16) ran |= 32u; else bad |= 6;
    if (switch_cases(3, 2) == 10) ran |= 64u; else bad |= 7;
    if (bad) return bad;
    return ran == 127u ? 0 : 100;
}
