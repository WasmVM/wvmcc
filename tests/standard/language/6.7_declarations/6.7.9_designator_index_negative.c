/* 6.7.9_designator_index_negative.c — LANG-6.7.9-11 (#202).
 * One test per ROW (-DROW=n). 6.7.9p6: the index of a `[n]` designator shall
 * be nonnegative. Rows 1-5 are compile-fail, each passing only on
 * "designator index is negative" at the index; before #202 all five compiled
 * with no diagnostic. Row 6, index 0, must compile. */
struct S { int a[4]; };
#if ROW == 1
static struct S v = { .a[-1] = 1 };                         /* nested, file scope */
#elif ROW == 2
int main(void) { struct S t = { .a[-1] = 2 }; return t.a[0]; }  /* nested, block scope */
#elif ROW == 3
static int h[4] = { [-1] = 1 };                             /* outermost, file scope */
#elif ROW == 4
int main(void) { int h[4] = { [-1] = 1 }; return h[0]; }        /* outermost, block scope */
#elif ROW == 5
int main(void) { static int h[4] = { [-1] = 1 }; return h[0]; } /* outermost, block-scope static */
#elif ROW == 6
static struct S v = { .a[0] = 1 };                          /* control: index 0 */
int main(void) { int h[4] = { [0] = 1 }; return h[0] - v.a[0]; }
#else
#error "select a row with -DROW=1..6"
#endif
#if ROW == 1 || ROW == 3
int main(void) { return 0; }
#endif
