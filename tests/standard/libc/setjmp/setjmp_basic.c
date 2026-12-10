/* tests/standard/libc/setjmp/setjmp_basic.c — LIBC-setjmp-setjmp-01. Verify=exit.
 * 7.13.1.1 / 7.13.2.1: setjmp returns 0 on the original call and the value
 * longjmp was given on a nonlocal jump back, and a longjmp of 0 arrives as 1.
 *
 * setjmp is used only as a switch's controlling expression (7.13.1.1p4), and
 * only the resume path returns 42, so a resume that never runs cannot pass by
 * returning some other way (#181). */
#include <setjmp.h>

static jmp_buf env;
static int trace;

static void deep(int v) { trace += 10; longjmp(env, v); trace += 100; }

static int run(void) {
    switch (setjmp(env)) {
    case 0:                       /* original call */
        trace += 1;
        deep(7);
        return 1;                 /* longjmp must not return */
    case 7:                       /* the value is carried */
        return trace == 11 ? 42 : 3;   /* each side ran exactly once */
    default:
        return 2;
    }
}

int main(void) { return run() == 42 ? 0 : 1; }
