/* 6.7.9_designator_unknown_member.c — LANG-6.7.9-11 (#209).
 * Verify=compile-fail, one test per ROW (-DROW=n), each passing only on its
 * error at the member name's line and column, reported once. 6.7.9p7: the
 * identifier in a member designator shall name a member of the current
 * object. Before #209 the block-scope rows and row 3 compiled with no
 * diagnostic, and the other file-scope rows were reported with no location
 * (rows 1-2) or at 0:0 (row 4). */
struct In { int x, y; };
struct N { struct In in; int z; };
union U { int a; long b; };
#if ROW == 1
static struct In v = { .zz = 1 };                                       /* top level, file scope */
#elif ROW == 2
static struct N v = { .in.x = 1, .in.zz = 3 };                          /* in a chain, file scope */
#elif ROW == 3
static struct N v = { .in = { .zz = 3 } };                              /* in nested braces, file scope */
#elif ROW == 4
static struct In v[2] = { [0].zz = 1 };                                 /* after an index, file scope */
#elif ROW == 5
int main(void) { struct In w = { .zz = 1 }; return w.x; }               /* top level, block scope */
#elif ROW == 6
int main(void) { static struct In w = { .zz = 1 }; return w.x; }        /* top level, function-local static */
#elif ROW == 7
int main(void) { struct N w = { .in.zz = 3 }; return w.z; }             /* in a chain, block scope */
#elif ROW == 8
int main(void) { static struct N w = { .in.zz = 3 }; return w.z; }      /* in a chain, function-local static */
#elif ROW == 9
int main(void) { struct N w = { .in = { .zz = 3 } }; return w.z; }      /* in nested braces, block scope */
#elif ROW == 10
int main(void) { static struct N w = { .in = { .zz = 3 } }; return w.z; } /* in nested braces, function-local static */
#elif ROW == 11
int main(void) { union U w = { .zz = 1 }; return w.a; }                 /* a union, block scope */
#else
#error "select a row with -DROW=1..11"
#endif
#if ROW <= 4
int main(void) { return 0; }
#endif
