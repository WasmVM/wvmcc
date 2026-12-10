/* LANG-6.4.6-03 (#217) control — the same constructs as the rejected rows, with
 * every `)` and `]` present, still compile. */
int g(int);
int a[3];
int f(int a);
_Alignas(8) int y;
int g(int v) { return v; }
int f1(void) { return (0); }
int f3(void) { int b[2] = {0}; return b[0]; }
int f5(void) { if (1) return 0; return 1; }
int f6(void) { return g(1); }
int f7(void) { return (int)(1); }
