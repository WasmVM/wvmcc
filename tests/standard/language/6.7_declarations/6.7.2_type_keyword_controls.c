/* LANG-6.7.2-03, LANG-6.7.2-02 (#175) controls. Verify=run, exit 0. Uses of
 * _Complex and _Atomic in a group the preprocessor skips are not uses; the
 * neighbouring specifiers and qualifiers, identifiers merely spelled like the
 * keywords, and typedef names (declared, chained, shadowed, as a member and
 * parameter type) still compile and run. Each group returns its own code. */
#ifndef __STDC_NO_COMPLEX__
double _Complex never_compiled_c;
#endif
#ifndef __STDC_NO_ATOMICS__
_Atomic int never_compiled_a;
#endif
float f1 = 1.5f;
double d1 = 2.5;
long double ld1 = 3.5;
_Bool b1 = 1;
const volatile int cv1 = 4;
int *const restrict pr1 = 0;
int *volatile pv1 = 0;
_Alignas(8) int al1 = 5;
_Thread_local int tl1 = 6;
int Complex = 7, Atomic = 8, complex_obj = 9;
typedef int T;
T t1 = 10;
T *tp1 = &t1;
typedef T U;
U u1 = 11;
struct S { T m; const int k; } s1 = { 12, 13 };
enum E { EA = 14 };
enum E e1 = EA;
int a1 = 15, *a2 = &a1;
unsigned long z1 = sizeof(int *const);
unsigned long z2 = sizeof(volatile double);
int f(void) { int T = 16; return T; }
int g(T x) { return x; }
int main(void) {
    if (f1 != 1.5f || d1 != 2.5 || ld1 != 3.5 || b1 != 1 || cv1 != 4) return 1;
    if (pr1 != 0 || pv1 != 0 || al1 != 5 || tl1 != 6) return 2;
    if (Complex != 7 || Atomic != 8 || complex_obj != 9) return 3;
    if (t1 != 10 || *tp1 != 10 || u1 != 11 || s1.m != 12 || s1.k != 13) return 4;
    if (e1 != 14 || *a2 != 15 || z1 != 8 || z2 != 8) return 5;
    if (f() != 16 || g(17) != 17) return 6;
    return 0;
}
