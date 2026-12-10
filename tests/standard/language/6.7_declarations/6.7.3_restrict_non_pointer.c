/* 6.7.3_restrict_non_pointer.c — LANG-6.7.3-02 (#260, #266). Verify=compile-fail.
 * 6.7.3p2: "Types other than pointer types whose referenced type is an object
 * type shall not be restrict-qualified." A `restrict` in the declaration
 * specifiers qualifies the type the specifiers name; when that type is not a
 * pointer it is an error at the `restrict` keyword, whatever the declarator
 * derives from it, at every scope and in every place specifiers appear.
 * Compiled with -DROW=n, each row is reported once at host cc's line and
 * column (rows 15 and 21: twice, at the same position, once per declarator).
 * Row 22 is a control: a restrict-qualified pointer to a function type named
 * by a typedef is #254's error only. */
#if ROW == 1
int main(void) { int restrict ri = 0; return ri; }
#elif ROW == 2
static restrict int (*FPq)(int);
int main(void) { return FPq == 0 ? 0 : 1; }
#elif ROW == 3
int x;
restrict int *p = &x;
#elif ROW == 4
int restrict fi;
#elif ROW == 5
int f5(void) { int x = 0; restrict int *p = &x; return *p; }
#elif ROW == 6
int f6(void) { restrict int (*fp)(int) = 0; return fp != 0; }
#elif ROW == 7
typedef int I; int f7(void) { restrict I bi = 0; return bi; }
#elif ROW == 8
typedef int I; restrict I ti;
#elif ROW == 9
int f9(void) { static int restrict si; return si; }
#elif ROW == 10
void f(restrict int *pp);
#elif ROW == 11
struct S1 { restrict int *m; };
#elif ROW == 12
int *r12(void) { return (restrict int *)0; }
#elif ROW == 13
typedef restrict int RI;
#elif ROW == 14
restrict int *rf(void);
#elif ROW == 15
int f15(void) { restrict int *a = 0, *b = 0; return a == b; }
#elif ROW == 16
int f16(void) { const restrict int *cp = 0; return cp != 0; }
#elif ROW == 17
int f17(void) { int n = 0; for (int restrict i = 0; i < 1; ++i) n++; return n; }
#elif ROW == 18
restrict int x;
#elif ROW == 19
static const int restrict sc = 0;
#elif ROW == 20
int restrict ar[3];
#elif ROW == 21
int restrict a, b;
#elif ROW == 22
typedef int (*FP)(int); restrict FP r8;
#endif
