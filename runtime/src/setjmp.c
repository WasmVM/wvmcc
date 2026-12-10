/* setjmp.c — the longjmp half of nonlocal jumps (C17 7.13.2.1).
 *
 * setjmp itself has no code here: it is a compiler builtin, because a call
 * that returns twice cannot be a function. What lives here is longjmp, and
 * the exception tag it throws.
 *
 * This translation unit owns `env.__wvmcc_longjmp`: using
 * __builtin_wvmcc_longjmp is what makes wvmcc define and export the tag rather
 * than import it, so exactly one module defines it and every TU that calls
 * setjmp imports it. That is also why setjmp needs libc.
 */
#include <setjmp.h>

_Noreturn void longjmp(jmp_buf env, int val) {
    /* 7.13.2.1p4: setjmp sees 1 when longjmp was passed 0, so that the value
     * setjmp returns always distinguishes a jump from the original call. */
    __builtin_wvmcc_longjmp(env, val == 0 ? 1 : val);
}
