/* 6.7.9_braced_scalar_address_taken.c — LANG-6.7.9-01 (#286). Verify=exit.
 * 6.7.9p11: the initializer for a scalar may be enclosed in braces, and the
 * initial value is that of the expression after conversion. An automatic
 * scalar whose address is taken lives in the frame, and a braced initializer
 * stored nothing there (`int c = {1}; &c` read 0). Each row returns its own
 * code; host cc returns 0. */
int g = 7;
int main(int argc, char **argv) {
    (void)argv;
    { int c = {1}; int *p = &c; if (c != 1) return 1; (void)p; }            /* R1 issue row 1 */
    { int c = {2}; int *p = &c; if (*p != 2) return 2; }                    /* R2 issue row 2 */
    { int c = {3}; int r = c; int *p = &c; (void)p; if (r != 3) return 3; } /* R3 address taken after the read */
    { int c = {argc + 3}; int *p = &c; if (*p != 4) return 4; }             /* R4 not a constant */
    { char c = {'a'}; char *p = &c; if (*p != 'a') return 5; }              /* R5 char */
    { double c = {2.5}; double *p = &c; if (*p != 2.5) return 6; }          /* R6 double */
    { int *c = {&g}; int **p = &c; if (*p != &g || **p != 7) return 7; }    /* R7 pointer */
    { long long c = {1LL << 40}; long long *p = &c; if (*p != 1LL << 40) return 8; } /* R8 long long */
    { _Bool c = {2}; _Bool *p = &c; if (*p != 1) return 9; }                /* R9 _Bool: converted (6.7.9p11) */
    { unsigned char c = {300}; unsigned char *p = &c; if (*p != 44) return 10; } /* R10 converted */
    return 0;
}
