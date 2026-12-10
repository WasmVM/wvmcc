/* LANG-6.5.1-04 (#215) control — names declared with linkage are
 * declared, wherever their definition is: block-scope `extern` objects and
 * function declarations, and file-scope `extern` ones. This file compiles
 * (`-c`); the definitions are not in this translation unit. (The value a
 * file-scope initializer gets from `&ev` is wrong today: #220.) */
extern int ev;
extern float ef(float);
static int *q = &ev;
static float (*p)(float) = ef;
int f1(void) { extern int ext_x; return ext_x; }
int f2(void) { int g(int); return g(1); }
int f3(void) { extern int g2(int); return g2(1); }
int f4(void) { extern int ext_y; return ext_y; }
int f5(void) { extern int ext_y; return ext_y + 1; }
int f6(void) { return (q != 0) + (p != 0); }
