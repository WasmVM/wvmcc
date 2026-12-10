/* 6.7.9_designator_index_out_of_range.c — LANG-6.7.9-11 (#184).
 * Verify=compile-fail, one test per ROW (-DROW=n), each passing only on
 * "designator index out of range" at the index. 6.7.9p6: the index of a
 * `[n]` designator shall be less than the size of the array it designates,
 * and in a designator list that array is the subobject named so far (6.7.9p17).
 * Before #184 rows 1-4 and 6-7 compiled with no diagnostic; at block scope
 * they then trapped at run time. Row 5 was already rejected. */
struct S { int a; int arr[4]; };
struct W { struct S s; int canary; };
#if ROW == 1
static struct S v = { .arr[5] = 1 };                  /* nested, file scope */
#elif ROW == 2
int main(void) { struct S t = { .arr[5] = 9 }; return t.a; }      /* nested, block scope */
#elif ROW == 3
int main(void) { struct W w = { .s = { .arr[5] = 7 } }; return w.canary; }  /* in a braced member */
#elif ROW == 4
int main(void) { int h[4] = { [5] = 1 }; return h[0]; }          /* outermost, block scope */
#elif ROW == 5
static struct S v[2] = { [1].arr[4] = 1 };            /* through an array, file scope */
#elif ROW == 6
int main(void) { int m[2][3] = { [1][3] = 1 }; return m[0][0]; } /* second index, block scope */
#elif ROW == 7
int main(void) { struct W w = { { 0, { [4] = 1 } }, 2 }; return w.canary; }  /* positional braces */
#else
#error "select a row with -DROW=1..7"
#endif
#if ROW == 1 || ROW == 5
int main(void) { return 0; }
#endif
