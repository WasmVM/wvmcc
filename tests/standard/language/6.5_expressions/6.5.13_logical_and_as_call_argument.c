/* LANG-6.5.13-04 — A logical AND expression used as a function-call argument
 * yields 0 or 1 and leaves the other, already-evaluated arguments intact
 * (ISO C17 6.5.13p3, 6.5.2.2p4). This is a regression guard for #120: the
 * codegen emitted `&&` as a typed-result `if` block sitting above the
 * already-pushed earlier argument slots on the WasmVM value stack; the
 * interpreter dropped the operand beneath, so `f(9, a && b)` passed the `&&`
 * result where `9` belonged. The same corruption hit `||` and the operators
 * wrapped in arithmetic; ternary, `!` and comparisons were unaffected. */

static int take2(int x, int y) { return x * 100 + y; }
static int take3(int x, int y, int z) { return (x * 100 + y) * 100 + z; }

int main(void)
{
    volatile int a = 5, b = 7, z = 0;

    /* `&&` as the second argument: the first slot must survive. */
    if (take2(9, a && b) != 901) return 1;

    /* Short-circuit to 0: earlier slot still intact. */
    if (take2(9, z && b) != 900) return 2;

    /* Wrapped in arithmetic — same lowering, same clobber previously. */
    if (take2(9, (a && b) + 0) != 901) return 3;

    /* `&&` in a middle slot: arguments on both sides preserved. */
    if (take3(9, a && b, 3) != 90103) return 4;

    /* `&&` as an operand of a binary operator preserves the left operand. */
    if (9 + (a && b) != 10) return 5;

    return 0;
}
