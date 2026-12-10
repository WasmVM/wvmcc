/* tests/standard/libc/setjmp/longjmp_zero.c — LIBC-setjmp-longjmp-01. Verify=exit.
 * 7.13.2.1p4: longjmp(env, 0) makes setjmp return 1, so its result always tells
 * a jump apart from the original call.
 *
 * setjmp is used only as a switch's controlling expression (7.13.1.1p4), and
 * only the resume path returns 42, so a resume that never runs cannot pass by
 * returning some other way (#181). */
#include <setjmp.h>

static jmp_buf env;

static void deep(void) { longjmp(env, 0); }

static int run(void) {
    switch (setjmp(env)) {
    case 0: deep(); return 1;
    case 1: return 42;
    default: return 2;
    }
}

int main(void) { return run() == 42 ? 0 : 1; }
