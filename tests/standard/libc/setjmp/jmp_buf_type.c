/* tests/standard/libc/setjmp/jmp_buf_type.c — LIBC-setjmp-jmp_buf-01. Verify=exit.
 * 7.13p2: jmp_buf is an array type able to hold the information needed to
 * restore a calling environment, so declaring one and passing it works. */
#include <setjmp.h>

static long *taken;
static void take(long *p) { taken = p; }

int main(void) {
    jmp_buf env;
    if (sizeof(jmp_buf) < sizeof(long)) return 1;
    take(env);                     /* array type: decays to a pointer */
    if (taken == 0) return 2;
    return 0;
}
