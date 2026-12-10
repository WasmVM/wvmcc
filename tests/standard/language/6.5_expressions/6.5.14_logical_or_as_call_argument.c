/* LANG-6.5.14-04 — A logical OR expression used as a function-call argument
 * yields 0 or 1 and leaves the other, already-evaluated arguments intact
 * (ISO C17 6.5.14p3, 6.5.2.2p4). Regression guard for #120 — see the
 * companion `&&` test (LANG-6.5.13-04) for the mechanism: the typed-result
 * `if` lowering of the short-circuit operators clobbered the argument slot
 * beneath it on the WasmVM value stack. */

static int take2(int x, int y) { return x * 100 + y; }
static int take3(int x, int y, int z) { return (x * 100 + y) * 100 + z; }

int main(void)
{
    volatile int a = 5, z = 0;

    /* `||` as the second argument, short-circuit taken (LHS != 0). */
    if (take2(9, a || z) != 901) return 1;

    /* `||` deciding via the RHS (LHS == 0). */
    if (take2(9, z || a) != 901) return 2;

    /* Both zero: result 0, earlier slot intact. */
    if (take2(9, z || 0) != 900) return 3;

    /* Wrapped in arithmetic — same lowering, same clobber previously. */
    if (take2(9, (a || z) + 0) != 901) return 4;

    /* `||` in a middle slot: arguments on both sides preserved. */
    if (take3(9, a || z, 3) != 90103) return 5;

    /* `||` as an operand of a binary operator preserves the left operand. */
    if (9 + (a || z) != 10) return 6;

    return 0;
}
