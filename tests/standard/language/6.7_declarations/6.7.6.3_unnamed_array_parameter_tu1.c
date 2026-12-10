/* 6.7.6.3_unnamed_array_parameter_tu1.c — LANG-6.7.6.3-08 (#191). Verify=exit.
 * Calls made through prototypes whose array parameters have no name; the
 * functions are defined in _tu2.c, so the call is built from these
 * prototypes alone (6.7.6.3p7: each parameter is adjusted to a pointer). */
int f(int [1]);
int g(int [][2]);

int main(void) {
    int x[1] = { 41 };
    int m[2][2] = { { 1, 2 }, { 3, 4 } };
    if (f(x) != 42) return 1;
    if (g(m) != 3) return 2;
    return 0;
}
