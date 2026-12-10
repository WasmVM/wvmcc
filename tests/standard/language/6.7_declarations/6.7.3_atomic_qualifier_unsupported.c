/* LANG-6.7.3-08 (#175) — 6.7.3p3 (constraint): the _Atomic qualifier shall
 * not be used if the implementation does not support atomic types. wvmcc
 * defines __STDC_NO_ATOMICS__ (6.10.8.3), so each row is rejected at its
 * _Atomic keyword: in the declaration specifiers (rows 1, 2, 6), after the `*`
 * of a declarator (3) or of a type name (4), in a parameter's array brackets
 * (5) and in the type name of va_arg (7). Host cc supports atomic types and
 * accepts rows 1-6 (row 7 it rejects for a reason of its own), so the
 * location is the keyword's, not host cc's. One row per -DROW=n. */
#include <stdarg.h>
#if ROW == 1
_Atomic int ai;
#elif ROW == 2
int f(void) { _Atomic int x = 0; return x; }
#elif ROW == 3
int * _Atomic pa;
#elif ROW == 4
unsigned long s = sizeof(int * _Atomic);
#elif ROW == 5
void g(int a[_Atomic 3]);
#elif ROW == 6
struct T { _Atomic int m; };
#elif ROW == 7
int h(int n, ...) { va_list ap; va_start(ap, n); int *q = va_arg(ap, int * _Atomic); va_end(ap); return q != 0; }
#endif
