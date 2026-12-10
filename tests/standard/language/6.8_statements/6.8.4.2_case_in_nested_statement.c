/* LANG-6.8.4.2-01 (#167) — a case or default label may label a statement
 * nested anywhere inside the switch body, not only a direct item of it
 * (ISO C17 6.8.4.2p4: it is accessible within the closest enclosing switch;
 * p5: control jumps to the matching label). Each group sets one bit of the
 * exit code when it is wrong, so a failing run shows every group at once:
 * 1 Duff's device, 2 block, 4 if, 8 for, 16 while, 32 do, 64 long long. */

/* Duff's device: case labels inside the body of a do-while. */
static int duff(int count)
{
    int to = 0, n = (count + 3) / 4;
    switch (count % 4) {
    case 0: do { to++;
    case 3:      to++;
    case 2:      to++;
    case 1:      to++;
            } while (--n > 0);
    }
    return to;
}

/* A case label inside an inner compound statement (here before any
 * direct case label of the switch). */
static int in_block(int x)
{
    int r = 0;
    switch (x) {
        {
        case 1: r = 10; break;
        }
    default: r = 99;
    }
    return r;
}

/* A case label inside the body of an if; the condition is not evaluated
 * when control jumps to the label. */
static int if_calls;
static int cond(void) { if_calls++; return 0; }
static int in_if(int x)
{
    int r = 0;
    switch (x) {
    case 0: r = 1; break;
        if (cond()) {
        case 2: r = 20;
        }
        break;
    default: r = 99;
    }
    return r;
}

/* Case labels inside for, while and do bodies: entering skips the for
 * initializer and the first condition test; later iterations behave
 * normally. */
static int in_for(int x)
{
    int i = 100, s = 0;
    switch (x) {
        for (i = 0; i < 3; i++) {
        case 1: s += 1;
        }
    }
    return s * 1000 + i;   /* from i = 100: one pass, then i = 101 fails i < 3 */
}

static int in_while(int x)
{
    int n = 0;
    switch (x) {
        while (n < 3) {
        case 1: n++;
        }
    }
    return n;
}

static int in_do(int x)
{
    int n = 0;
    switch (x) {
        do {
        default: n++;
        } while (n < 3);
    }
    return n;
}

/* A nested case label under a 64-bit controlling expression is compared in
 * that width (#166): 1 shares only the low 32 bits of the label's value. */
static int in_ll(long long x)
{
    int r = 0;
    switch (x) {
        do {
        case 0x100000001LL: r = 1;
        } while (0);
    }
    return r;
}

int main(void)
{
    int bad = 0;
    if (duff(7) != 7 || duff(8) != 8 || duff(1) != 1 || duff(6) != 6) bad |= 1;
    if (in_block(1) != 10 || in_block(5) != 99) bad |= 2;
    if (in_if(2) != 20 || in_if(5) != 99 || in_if(0) != 1 || if_calls != 0) bad |= 4;
    if (in_for(1) != 1101 || in_for(0) != 100) bad |= 8;
    if (in_while(1) != 3 || in_while(0) != 0) bad |= 16;
    if (in_do(7) != 3) bad |= 32;
    if (in_ll(0x100000001LL) != 1 || in_ll(1) != 0) bad |= 64;
    return bad;
}
