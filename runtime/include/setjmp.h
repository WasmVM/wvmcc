/* setjmp.h — nonlocal jumps (C17 7.13).
 *
 * wvmcc carries a nonlocal jump on a Wasm exception tag: longjmp throws
 * `env.__wvmcc_longjmp`, and every function that calls setjmp catches it. The
 * tag is defined and exported by setjmp.c, so setjmp needs libc — it is not
 * available under -ffreestanding.
 *
 * setjmp has to be a macro over a compiler builtin, not a function: a call
 * that returns twice cannot be expressed as one, and the compiler must see the
 * call to know which function to make catchable. 7.13.1.1p1 requires the macro
 * anyway, and p3 already restricts where an invocation may appear.
 */
#ifndef _SETJMP_H
#define _SETJMP_H

/* The saved environment: [0] is the frame the setjmp ran in, [1] is which
 * setjmp call it was. Both are written by __builtin_setjmp and read by the
 * catch, so the layout is shared with the compiler (FunctionCodegen).
 *
 * An array type, per 7.13p2, so that passing one decays to a pointer and the
 * callee sees the caller's buffer. */
typedef long jmp_buf[2];

#define setjmp(env) __builtin_setjmp(env)

_Noreturn void longjmp(jmp_buf env, int val);

#endif /* _SETJMP_H */
