/* 6.7.9_braced_scalar_address_taken_controls.c — LANG-6.7.9-01 (#286).
 * Verify=exit. Controls for 6.7.9_braced_scalar_address_taken.c: the forms
 * that were already right (unbraced, address not taken, static), and the
 * braced initializers of the same declaration path that the fix must not
 * change (a struct, a braced scalar element, an array of one, a pointer). */
int main(void) {
    { int c = 1; int *p = &c; if (c != 1 || *p != 1) return 1; }            /* C1 unbraced, address taken */
    { int c = {2}; if (c != 2) return 2; }                                  /* C2 braced, address not taken */
    { static int c = {3}; int *p = &c; if (c != 3 || *p != 3) return 3; }   /* C3 static */
    { struct { int a, b; } s = {4, 5}; int *p = &s.a; if (*p != 4 || s.b != 5) return 4; } /* C4 braced struct */
    { int a[2] = { {6}, 7 }; int *p = a; if (p[0] != 6 || p[1] != 7) return 5; } /* C5 braced scalar element (#188) */
    { int a[1] = {8}; int *p = a; if (*p != 8) return 6; }                  /* C6 array of one */
    { int x = 9; int *c = {&x}; if (*c != 9) return 7; }                    /* C7 braced pointer, not taken */
    return 0;
}
