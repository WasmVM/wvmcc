/* LANG-6.7.6.2-03, LANG-6.5.3.4-04 (#295) — pointers to variable length
 * arrays at block scope, and variably modified type names in casts, compound
 * literals and `sizeof`. The bounds of a variably modified type are evaluated
 * where its declaration or type name is reached (6.8p3) and fixed from then on
 * (6.7.6.2p5); `p + i`, `p - q`, `p[i]` and `sizeof *p` use the run-time size
 * of the array pointed to. `sizeof` of a variably modified type that is not a
 * VLA type is a constant and does not evaluate its bounds (6.7.6.2p5 leaves
 * that unspecified). A VLA allocated after a pointer to a VLA in the same block
 * is released on the way out (6.2.4p7). Exit code: the number of the first
 * failed row. */

extern unsigned long __stack_pointer;

static int b[12];
static void fill(void) { for (int i = 0; i < 12; i++) b[i] = i; }
static int k;
static int g(void) { ++k; return 4; }

static int p05(int n) { int (*p)[n] = (void *)b; return p[2][1]; }
static int p06(int n) {
    int (*p)[n] = (void *)b;
    int (*q)[n] = p + 2;
    q--; q += 1;
    return (int)(q - p) * 100 + (int)sizeof *p + (*q)[1];
}
static int p11(int n) {
    int a[n];
    for (int i = 0; i < n; i++) a[i] = i + 1;
    int (*p)[n] = &a;
    return (*p)[2] + (int)sizeof *p;
}
static int p12(int n) {   /* the bound stays as it was at the declaration */
    int (*p)[n] = (void *)b;
    n = 1;
    return (int)sizeof *p + (int)((char *)(p + 1) - (char *)p);
}
static int s02(int n) {   /* sizeof evaluates *p++ */
    int (*p)[n] = (void *)b;
    int s = (int)sizeof *p++;
    return s + (int)((char *)p - (char *)b) * 10;
}
static int q08(int n, int c) {
    int (*p)[n] = (void *)b, (*q)[n] = (void *)(b + 4);
    return (int)sizeof *(c ? p : q) + (c ? p : q)[1][0];
}
static int q10(int n) {   /* an array of pointers to a VLA, a VLA of them */
    int (*ps[2])[n];
    ps[1] = (void *)b;
    int (*pv[n])[n];
    pv[3] = ps[1];
    return pv[3][2][1] + (int)sizeof ps + (int)sizeof pv * 100;
}
static int p09(int n) { return ((int (*)[n])b)[2][1]; }
static int s03(void) {    /* a cast's bound is evaluated once, with the cast */
    k = 0;
    int v = ((int (*)[g()])b)[2][1];
    return v + k * 100;
}
static int s04(void) {    /* not a VLA type: constant, bound not evaluated */
    k = 0;
    int s = (int)sizeof(int (*)[g()]) + (int)_Alignof(int (*)[g()]);
    return s + k * 100;
}
static int s05(int n) { return (int (*)[n]){ (void *)b }[2][1]; }
static int q02(int n) {   /* a static pointer to a VLA */
    static int (*p)[n];
    p = (void *)b;
    return (int)sizeof *p + (*p)[5];
}
static int u02(int n) {   /* sizeof of a pointer to a VLA is a constant */
    int (*p)[n] = 0;
    enum { E = sizeof p };
    return E + (int)sizeof p;
}
static int release(int n) {   /* SP after leaving the scope */
    unsigned long sp0 = __stack_pointer;
    for (int i = 0; i < 3; i++) {
        int (*p)[n] = (void *)b;
        int a[n];
        a[0] = (*p)[1];
        if (i == 1) break;
    }
    unsigned long sp1 = __stack_pointer;
    {
        int (*p)[n] = (void *)b;
        int a[n];
        a[0] = (*p)[1];
        if (a[0] == 1) goto out;
    }
out:;
    unsigned long sp2 = __stack_pointer;
    return sp1 == sp0 && sp2 == sp0 ? 0 : 1;
}
static int release2(int n) {  /* a goto back inside both scopes releases nothing */
    int (*p)[n] = (void *)b;
    int a[n];
    a[0] = 5;
    int iter = 0;
    unsigned long sp_at = 0;
L:
    if (iter == 0) sp_at = __stack_pointer;
    else if (__stack_pointer != sp_at) return 1;
    if (iter++ < 2) goto L;
    return a[0] == 5 && (*p)[1] == 1 ? 0 : 2;
}

int main(void) {
    fill();
    if (p05(4) != 9) return 1;
    if (p06(4) != 225) return 2;
    if (p11(3) != 15) return 3;
    if (p12(4) != 32) return 4;
    if (s02(4) != 176) return 5;
    if (q08(4, 0) != 24) return 6;
    if (q10(4) != 9 + 16 + 3200) return 7;
    if (p09(4) != 9) return 8;
    if (s03() != 109) return 9;
    if (s04() != 16) return 10;
    if (s05(4) != 9) return 11;
    if (q02(4) != 21) return 12;
    if (u02(4) != 16) return 13;
    if (release(4) != 0) return 14;
    if (release2(4) != 0) return 15;
    return 0;
}
