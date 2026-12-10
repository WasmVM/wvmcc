/* 6.7.9_scalar_brace_controls.c — LANG-6.7.9-01 (#287).
 * Verify=exit. Controls for 6.7.9_scalar_nested_braces.c and
 * 6.7.9_scalar_empty_braces.c: a scalar initialized by one value, braced once
 * or not braced, at every storage class (C1-C8), `{0}` for aggregates and
 * scalars (C9) and a scalar compound literal (C10) still compile and take
 * their values. */
struct S { int a, b; };
int g1 = {1};                                                          /* C7 file scope, braced */
int g2 = 1;                                                            /* C8 file scope */
struct S g9s = {0}; int g9a[2] = {0}; int g9c = {0};                   /* C9 file scope {0} */
int main(void) {
    { int c = {1}; if (c != 1) return 1; }                             /* C1 automatic, braced */
    { int c = 1; if (c != 1) return 2; }                               /* C2 automatic */
    { int c = {1}; int *p = &c; if (*p != 1) return 3; }               /* C3 address taken, braced */
    { int c = 1; int *p = &c; if (*p != 1) return 4; }                 /* C4 address taken */
    { static int c = {1}; if (c != 1) return 5; }                      /* C5 block static, braced */
    { static int c = 1; if (c != 1) return 6; }                        /* C6 block static */
    if (g1 != 1) return 7;
    if (g2 != 1) return 8;
    { struct S s = {0}; int a[2] = {0}; int c = {0}; static int sc = {0};
      if (s.a || s.b || a[0] || a[1] || c || sc || g9s.a || g9s.b || g9a[0] || g9a[1] || g9c)
          return 9; }                                                  /* C9 {0} */
    { int c = (int){1}; if (c != 1) return 10; }                       /* C10 compound literal */
    return 0;
}
