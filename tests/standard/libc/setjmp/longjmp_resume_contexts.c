/* tests/standard/libc/setjmp/longjmp_resume_contexts.c — #181. Verify=exit.
 * 7.13.2.1p3: after longjmp, execution continues as if the corresponding
 * setjmp had just returned the value given, here with setjmp in two contexts
 * 7.13.1.1p4 permits (an equality operand that is the whole controlling
 * expression of an if, and the whole controlling expression of a switch).
 * The repro from #181; each function returns its passing value only from the
 * resume path. */
#include <setjmp.h>
#include <stdio.h>

static jmp_buf env;
static volatile int stage = 0;

static void bottom(void) { stage = 1; longjmp(env, 7); }

static int f_if(void) {
    if (setjmp(env) == 0) { bottom(); return 1; }
    printf("f_if resumed, stage=%d\n", stage);
    return 2;
}

static int f_switch(void) {
    switch (setjmp(env)) {
    case 0: bottom(); return 1;
    case 7: printf("f_switch resumed with 7\n"); return 7;
    default: return 3;
    }
}

int main(void) {
    int a = f_if();
    int b = f_switch();
    printf("f_if=%d (expected 2) f_switch=%d (expected 7)\n", a, b);
    return (a == 2 && b == 7) ? 0 : 1;
}
