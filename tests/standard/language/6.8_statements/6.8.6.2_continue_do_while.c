/* LANG-6.8.6.2-01 (#201) — in a `do` statement, `continue` jumps to the end of
 * the loop body, so the controlling expression is evaluated next (6.8.6.2p2).
 * Each row returns its own code when wrong; bounded so a skipped condition
 * cannot loop forever. One row per function. */
#include <setjmp.h>

/* R1: the condition is false, so `continue` ends the loop after one pass. */
static int r1(void)
{
    int n = 0;
    do {
        if (++n > 5) return 0;
        continue;
    } while (0);
    return n == 1;
}

/* R2: the condition is true twice and has a side effect; each `continue`
 * must still evaluate it, so it runs once per pass. */
static int r2(void)
{
    int n = 0, k = 0;
    do {
        if (++n > 10) return 0;
        continue;
    } while (++k < 3);
    return n == 3 && k == 3;
}

/* R3: `continue` inside a switch in the body refers to the do statement. */
static int r3(void)
{
    int n = 0, k = 0, tail = 0;
    do {
        if (++n > 10) return 0;
        switch (n) {
        case 1: continue;
        default: break;
        }
        tail++;
    } while (++k < 3);
    return n == 3 && k == 3 && tail == 2;
}

/* R4: setjmp is the controlling expression (#199) and the body has a
 * `continue`. The first pass's `continue` reaches the condition, which arms
 * env; the second pass jumps back to it, and the loop ends. */
static jmp_buf env;
static int body, m;
static void jump(void) { longjmp(env, 3); }
static int r4(void)
{
    body = 0;
    m = 0;
    do {
        if (++body > 10) return 0;
        if (m++ == 1) jump();
        continue;
    } while (setjmp(env) == 0);
    return body == 2 && m == 2;
}

int main(void)
{
    if (!r1()) return 1;   /* R1 */
    if (!r2()) return 2;   /* R2 */
    if (!r3()) return 3;   /* R3 */
    if (!r4()) return 4;   /* R4 */
    return 0;
}
