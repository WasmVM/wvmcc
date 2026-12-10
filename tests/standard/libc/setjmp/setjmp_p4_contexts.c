/* tests/standard/libc/setjmp/setjmp_p4_contexts.c — LIBC-setjmp-setjmp-02 (#187). Verify=exit.
 * 7.13.1.1p4: setjmp may be the entire controlling expression of a selection or
 * iteration statement, one operand of a relational or equality operator whose
 * other operand is an integer constant expression (that expression being the
 * entire controlling expression), the operand of ! (likewise), or the entire
 * expression of an expression statement, possibly cast to void. Each row arms
 * setjmp in one of those contexts, jumps back once and checks it resumed there.
 * All rows already worked before #187 and guard against a regression. One row
 * per line. */
#include <setjmp.h>

static jmp_buf env;
static int n;
static void jump(void) { longjmp(env, 3); }

static int r1(void) { n = 0; if (setjmp(env)) return n == 1; n++; jump(); return 0; }                 /* R1 if */
static int r2(void) { n = 0; if (setjmp(env) == 0) { n++; jump(); } return n == 1; }                  /* R2 == constant */
static int r3(void) { n = 0; while (setjmp(env) < 3) { n++; jump(); } return n == 1; }                /* R3 < constant, while */
static int r4(void) { n = 0; if (!setjmp(env)) { n++; jump(); } return n == 1; }                      /* R4 ! */
static int r5(void) { n = 0; setjmp(env); if (n++ == 0) jump(); return n == 2; }                      /* R5 expression statement */
static int r6(void) { n = 0; (void)setjmp(env); if (n++ == 0) jump(); return n == 2; }                /* R6 cast to void */
static int r7(void) { n = 0; switch (setjmp(env)) { case 0: n++; jump(); return 0; default: return n == 1; } } /* R7 switch */
static int r8(void) { n = 0; for (; setjmp(env) == 0;) { n++; jump(); } return n == 1; }              /* R8 for */

int main(void) {
    if (!r1()) return 1;   /* R1 */
    if (!r2()) return 2;   /* R2 */
    if (!r3()) return 3;   /* R3 */
    if (!r4()) return 4;   /* R4 */
    if (!r5()) return 5;   /* R5 */
    if (!r6()) return 6;   /* R6 */
    if (!r7()) return 7;   /* R7 */
    if (!r8()) return 8;   /* R8 */
    return 0;
}
