/* LANG-6.5.3.2-07 — Unary `&` yields a pointer to its operand wherever the
 * operand appears: in any kind of statement, in any kind of expression, and
 * for a parameter as much as for a local (ISO C17 6.5.3.2p3, 6.9.1p9 — a
 * parameter is an object with automatic storage duration like any other).
 *
 * Regression guard for #123. Codegen decides which objects need a shadow-stack
 * slot in mem[1] by walking the function for `&x`; anything it missed stayed
 * in a Wasm local, and `&x` then emitted the variable's *value* as the
 * address, tagged as a mem[1] pointer:
 *
 *     local.get 0                    ;; x's value, not its address
 *     i64.const 0x1000000000000000   ;; mem[1] tag
 *     i64.or
 *
 * The callee wrote through that into the shadow stack, corrupting another
 * frame. No diagnostic, no trap, and the module passed validation.
 *
 * The walk skipped `do`/`while`, `switch`, `case`, `default` and labelled
 * statements, plus postfix `++`/`--` operands and `_Generic` associations;
 * parameters were never given a slot at all, whatever the walk found. `if`,
 * `while`, `for`, plain blocks and `return` were handled, which is why the
 * defect looked like it was about particular loops. */

static void set101(long *p) { *p = 101; }
static long set101_ret0(long *p) { *p = 101; return 0; }

/* --- statements --- */
static long in_if(void)      { long x = 1; if (1) set101(&x); return x; }
static long in_while(void)   { long x = 1; while (x == 1) set101(&x); return x; }
static long in_for(void)     { long x = 1; for (int i = 0; i < 1; ++i) set101(&x); return x; }
static long in_block(void)   { long x = 1; { set101(&x); } return x; }
static long in_do(void)      { long x = 1; do { set101(&x); } while (0); return x; }
static long in_case(void)    { long x = 1; switch (1) { case 1: set101(&x); break; } return x; }
static long in_default(void) { long x = 1; switch (9) { default: set101(&x); break; } return x; }
static long in_label(void)   { long x = 1; goto L; L: set101(&x); return x; }
static long in_switch_cond(void)
{
    long x = 1;
    switch ((int)set101_ret0(&x)) { case 0: break; default: break; }
    return x;
}

/* --- expressions --- */
static long in_postfix(void)
{
    long x = 1;
    long a[1] = {0};
    a[set101_ret0(&x)]++;      /* the operand of postfix ++ */
    return x;
}
static long in_generic(void)
{
    long x = 1;
    long r = _Generic(1, int: set101_ret0(&x), default: set101_ret0(&x));
    (void)r;
    return x;
}
static long in_ternary(void)  { long x = 1; long r = 1 ? set101_ret0(&x) : 0; (void)r; return x; }
static long in_comma(void)    { long x = 1; long r = (set101_ret0(&x), 7); (void)r; return x; }

/* --- parameters --- */
static long param_scalar(long x)     { set101(&x); return x; }
static long param_pointer(long *p)   { long **q = &p; **q = 101; return *p; }
static long param_shadowed(long q)
{
    /* An inner object of the same name is address-taken; the parameter is not,
     * and must keep its own value. */
    for (int i = 0; i < 1; ++i) { long r = 0; set101(&r); if (r != 101) return -1; }
    return q;
}

int main(void)
{
    if (in_if() != 101) return 1;
    if (in_while() != 101) return 2;
    if (in_for() != 101) return 3;
    if (in_block() != 101) return 4;
    if (in_do() != 101) return 5;
    if (in_case() != 101) return 6;
    if (in_default() != 101) return 7;
    if (in_label() != 101) return 8;
    if (in_switch_cond() != 101) return 9;

    if (in_postfix() != 101) return 10;
    if (in_generic() != 101) return 11;
    if (in_ternary() != 101) return 12;
    if (in_comma() != 101) return 13;

    if (param_scalar(1) != 101) return 14;
    { long v = 1; if (param_pointer(&v) != 101) return 15; if (v != 101) return 16; }
    if (param_shadowed(7) != 7) return 17;

    return 0;
}
