/* #296 — `[*]` outside a function prototype that is not a definition
 * (6.7.6.2p4, 6.7.6.3p12), the bounds of a variably modified parameter
 * (6.7.6.2p1, 6.5.1p2), and incompatible prototypes (6.7.6.3p15). Each row
 * must be rejected with exactly one error.
 *   1-3   `[*]` in a definition's parameter, outermost, inner, pointed-to
 *   4-6   `[*]` in a block-scope object, pointer and typedef
 *   7-9   `[*]` in `sizeof` and cast type names
 *   10    `[static *]` (6.7.6p1)
 *   11    a non-integer bound; 12: an undeclared identifier in a bound
 *   13    `int (*)[3]` against `int (*)[4]`; 14: `int [n][3]` against `[n][4]`; 15-17: `[*]` in `_Alignof`, `_Alignas` and compound-literal type names */
#if ROW == 1
int f(int n, int a[*]) { return a[0]; }
#elif ROW == 2
int f(int n, int a[n][*]) { return a[0][0]; }
#elif ROW == 3
int f(int n, int (*p)[*]) { return 0; }
#elif ROW == 4
int f(void) { int a[*]; return 0; }
#elif ROW == 5
int f(int *b) { int (*p)[*] = (void *)b; return 0; }
#elif ROW == 6
int f(void) { typedef int T[*]; return 0; }
#elif ROW == 7
int f(void) { return (int)sizeof(int[*]); }
#elif ROW == 8
int f(int *b) { int (*p)[2] = (int (*)[*])b; return 0; }
#elif ROW == 9
int f(int *b) { return (int)sizeof(int (*)[*]); }
#elif ROW == 10
void f(int n, int a[static *]);
#elif ROW == 11
void f(double d, int a[1][d]);
#elif ROW == 12
void f(int n, int a[n][nope]);
#elif ROW == 13
void f(int, int (*)[3]);
void f(int n, int (*a)[4]) { }
#elif ROW == 14
void f(int n, int a[n][3]);
void f(int n, int a[n][4]) { }
#elif ROW == 15
int f(void) { return (int)_Alignof(int[*]); }
#elif ROW == 16
int f(void) { _Alignas(int[*]) int x = 0; return x; }
#elif ROW == 17
int f(void) { return ((int[*]){1})[0]; }
#endif
