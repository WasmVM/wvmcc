/* tests/standard/libc/setjmp/longjmp_live_vla.c — LIBC-setjmp-longjmp-03 (#298).
 * Verify=exit.
 * 7.13.2.1p2: after longjmp, objects keep the values they had, so a VLA live
 * at the setjmp call survives the jump back to it, and allocations after the
 * resume do not overlap it. The behaviour is undefined only if execution has
 * left the VLA's scope in the interim, which no row does.
 *
 * wvmcc's shadow stack pointer is read through `__stack_pointer` into a local
 * first (reading it inside a variadic call's arguments would see the argument
 * spill). Each row returns 0 when correct; main reports the first failure.
 *   S1  a callee's frame after the resume must not land on `a`
 *   S2  a VLA declared after the resume must not land on `a`
 *   R3  two sites, the inner one in a nested VLA scope; a jump to the outer one
 *       puts SP back to its value at the outer call
 *   R4  a site in a loop body that declares a VLA, resumed every iteration:
 *       the stack does not grow
 *   R5  a jump out of a VLA scope opened after the site releases that VLA
 *   R6  `while (setjmp(e) < 3)` re-allocates a later VLA from the same SP
 *   R8  control: a VLA in the caller, setjmp and longjmp in a callee that has
 *       no VLA
 *   R9  frame A (setjmp + VLA) calls B (setjmp + VLA), which jumps to A's
 *       buffer through B's handler
 *   M1  (#295) as S2, with the 2-D VLAs `int a[n][m]` and `int b[n][m]`
 *   T1  (#295) as S2, with `T a` for a VLA typedef T: its declarator shows no
 *       variable bound, and the function must still save SP at the site */
#include <setjmp.h>

extern unsigned long __stack_pointer;

static jmp_buf e1, e2;
static volatile int sink;

static void clobber(void) {
    volatile int junk[256];
    for (int i = 0; i < 256; i++) junk[i] = -1;
    sink = junk[5];
}
static void jump(jmp_buf e, int v) { clobber(); longjmp(e, v); }

static int s1(int n) {
    int a[n];
    for (int i = 0; i < n; i++) a[i] = i + 1;
    if (setjmp(e1) == 0) jump(e1, 1);
    clobber();
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return s == n * (n + 1) / 2 ? 0 : 1;
}

static int s2(int n) {
    int a[n];
    for (int i = 0; i < n; i++) a[i] = i + 1;
    if (setjmp(e1) == 0) jump(e1, 1);
    int b[n];
    for (int i = 0; i < n; i++) b[i] = 100;
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return s == n * (n + 1) / 2 && b[0] == 100 ? 0 : 2;
}

static int r3(int n) {
    int a[n];
    for (int i = 0; i < n; i++) a[i] = 1;
    unsigned long sp_outer = __stack_pointer;
    if (setjmp(e1) != 0) {
        unsigned long sp_after = __stack_pointer;
        int b[n];
        for (int i = 0; i < n; i++) b[i] = 50;
        int s = 0;
        for (int i = 0; i < n; i++) s += a[i];
        return s == n && sp_after == sp_outer ? 0 : 3;
    }
    {
        int c[n];
        for (int i = 0; i < n; i++) c[i] = 2;
        if (setjmp(e2) == 0) jump(e1, 1);
        sink = c[0];
    }
    return 30;
}

static int r4(int n) {
    unsigned long sp0 = __stack_pointer, sp_first = 0;
    for (int it = 0; it < 1000; it++) {
        int a[n];
        a[0] = it;
        unsigned long before = __stack_pointer;
        if (setjmp(e1) == 0) jump(e1, 1);
        unsigned long after = __stack_pointer;
        if (a[0] != it || after != before) return 4;
        if (it == 0) sp_first = after;
        else if (after != sp_first) return 40;
    }
    return __stack_pointer == sp0 ? 0 : 41;
}

static int r5(int n) {
    int a[n];
    a[n - 1] = 9;
    unsigned long sp_site = __stack_pointer;
    volatile int pass = 0;
    if (setjmp(e1) != 0) {
        unsigned long sp = __stack_pointer;
        return sp == sp_site && a[n - 1] == 9 && pass == 1 ? 0 : 5;
    }
    pass = 1;
    {
        int big[n * 100];
        big[0] = 1;
        sink = big[0];
        jump(e1, 1);
    }
    return 50;
}

static int r6(int n) {
    int a[n];
    a[0] = 6;
    volatile int k = 0;
    unsigned long sp1 = 0;
    while (setjmp(e1) < 3) {
        int b[n];
        b[0] = k;
        unsigned long sp = __stack_pointer;
        if (k == 0) sp1 = sp;
        else if (sp != sp1) return 60;
        k++;
        jump(e1, k);
    }
    return a[0] == 6 ? 0 : 6;
}

static int r8_inner(void) {
    if (setjmp(e2) == 0) jump(e2, 1);
    return 0;
}
static int r8(int n) {
    int a[n];
    for (int i = 0; i < n; i++) a[i] = 8;
    int r = r8_inner();
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return r == 0 && s == 8 * n ? 0 : 8;
}

static int r9_b(int n) {
    int b[n];
    b[0] = 1;
    if (setjmp(e2) == 0) jump(e1, 1);
    return b[0];
}
static int r9(int n) {
    int a[n];
    for (int i = 0; i < n; i++) a[i] = 9;
    unsigned long sp_site = __stack_pointer;
    if (setjmp(e1) != 0) {
        clobber();
        unsigned long sp = __stack_pointer;
        int s = 0;
        for (int i = 0; i < n; i++) s += a[i];
        return s == 9 * n && sp == sp_site ? 0 : 9;
    }
    r9_b(n);
    return 90;
}

static int m1(int n, int m) {
    int a[n][m];
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) a[i][j] = i * m + j;
    if (setjmp(e1) == 0) jump(e1, 1);
    int b[n][m];
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) b[i][j] = -1;
    clobber();
    int s = 0;
    for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) s += a[i][j];
    return s == n * m * (n * m - 1) / 2 && b[0][0] == -1 ? 0 : 10;
}

static int t1(int n) {
    typedef int T[n];
    T a;
    for (int i = 0; i < n; i++) a[i] = i + 1;
    if (setjmp(e1) == 0) jump(e1, 1);
    T b;
    for (int i = 0; i < n; i++) b[i] = 100;
    int s = 0;
    for (int i = 0; i < n; i++) s += a[i];
    return s == n * (n + 1) / 2 && b[0] == 100 ? 0 : 11;
}

int main(void) {
    int r;
    if ((r = s1(8)) != 0) return r;
    if ((r = s2(8)) != 0) return r;
    if ((r = r3(16)) != 0) return r;
    if ((r = r4(16)) != 0) return r;
    if ((r = r5(16)) != 0) return r;
    if ((r = r6(16)) != 0) return r;
    if ((r = r8(16)) != 0) return r;
    if ((r = r9(16)) != 0) return r;
    if ((r = m1(4, 6)) != 0) return r;
    if ((r = t1(8)) != 0) return r;
    return 0;
}
