/* LANG-6.8.4.2-01 — `switch`: control jumps to the case whose constant equals
 * the converted controlling expression; if no case matches and there is a
 * `default` label, control jumps there; otherwise control passes beyond the
 * whole switch body (ISO C17 6.8.4.2p4, p5, p7). */

static int classify(int v)
{
    switch (v) {
    case 1:
        return 10;
    case 2:
        return 20;
    default:
        return 99;
    }
}

static int no_default(int v)
{
    int r = -1;
    switch (v) {
    case 7:
        r = 70;
        break;
    }
    return r; /* no match, no default: body is skipped entirely */
}

/* 64-bit controlling expressions (#166): the comparison is done in the
 * promoted type, so case constants above 2^32 must not match a value that
 * only shares their low 32 bits. Sparse cases use a compare chain; dense
 * cases use a jump table. */
static int sparse_ll(long long x)
{
    switch (x) {
    case 0x100000005LL:
        return 1;
    case 5:
        return 2;
    case -0x7FFFFFFF00000000LL:
        return 3;
    default:
        return 0;
    }
}

static int dense_ll(long long x)
{
    switch (x) {
    case 0x100000000LL:
        return 1;
    case 0x100000001LL:
        return 2;
    case 0x100000002LL:
        return 3;
    default:
        return 0;
    }
}

static int sparse_ul(unsigned long x)
{
    switch (x) {
    case 0xFFFFFFFF00000001UL:
        return 1;
    case 1UL:
        return 2;
    default:
        return 0;
    }
}

static int dense_ul(unsigned long x)
{
    switch (x) {
    case 0x8000000000000000UL:
        return 1;
    case 0x8000000000000001UL:
        return 2;
    default:
        return 0;
    }
}

int main(void)
{
    if (sparse_ll(0x100000005LL) != 1) return 20;
    if (sparse_ll(5) != 2) return 21;
    if (sparse_ll(-0x7FFFFFFF00000000LL) != 3) return 22;
    if (sparse_ll(0) != 0) return 23;
    if (dense_ll(0x100000001LL) != 2) return 24;
    if (dense_ll(0) != 0) return 25;              /* low 32 bits equal the minimum */
    if (dense_ll(1) != 0) return 26;
    if (dense_ll(0x200000001LL) != 0) return 27;  /* same low bits, other high bits */
    if (sparse_ul(0xFFFFFFFF00000001UL) != 1) return 28;
    if (sparse_ul(1UL) != 2) return 29;
    if (dense_ul(0x8000000000000001UL) != 2) return 30;
    if (dense_ul(1UL) != 0) return 31;

    if (classify(1) != 10) return 1;
    if (classify(2) != 20) return 2;
    if (classify(3) != 99) return 3;   /* default taken */
    if (classify(-5) != 99) return 4;

    if (no_default(7) != 70) return 5;
    if (no_default(8) != -1) return 6; /* past the body */

    /* The controlling expression undergoes integer promotion and the case
     * constants are converted to that type before comparison (6.8.4.2p5). */
    char c = 2;
    switch (c) {
    case 2L: /* long constant converted to the promoted type, matches */
        return 0;
    default:
        return 7;
    }
}
