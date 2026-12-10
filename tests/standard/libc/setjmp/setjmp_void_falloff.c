/* tests/standard/libc/setjmp/setjmp_void_falloff.c — #181. Verify=exit.
 * A void function that calls setjmp returns when it reaches its closing brace
 * (6.9.1p12), both on the original call and after a longjmp has resumed it.
 * Before #181's fix it never returned: running off the end branched back into
 * the function body. The test is registered with a short TIMEOUT so that a
 * regression fails rather than stalls the suite. */
#include <setjmp.h>

static jmp_buf env;
static int n, m;

static void jump(void) { longjmp(env, 1); }

/* Original call only: setjmp returns 0 and the body runs off its end. */
static void plain(void) { if (setjmp(env)) { n += 10; return; } n++; }

/* Resumed, then runs off its end. */
static void resumed(void) { if (setjmp(env) == 0) { m++; jump(); } m += 10; }

int main(void) {
    plain();
    if (n != 1) return 1;
    resumed();
    if (m != 11) return 2;
    return 0;
}
