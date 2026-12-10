/* 6.7.3_restrict_function_pointer.c — LANG-6.7.3-08 (#254). Verify=compile-fail.
 * 6.7.3p2: "Types other than pointer types whose referenced type is an object
 * type shall not be restrict-qualified." A pointer to a function type is
 * diagnosed wherever it is declared or named. Compiled with -DROW=n, each row
 * is one such pointer, reported once at host cc's line and column. */
typedef int F(int);
typedef int (*FP)(int);
#if ROW == 1
int (* restrict r1)(int);                        /* file scope */
#elif ROW == 2
int f2(void) { int (* restrict r2)(int) = 0; return r2 != 0; }   /* block scope */
#elif ROW == 3
void f3(int (* restrict p)(int));                /* prototype parameter */
#elif ROW == 4
void f4(int (* restrict p)(int)) { (void)p; }    /* definition parameter */
#elif ROW == 5
void f5(int (* restrict)(int));                  /* unnamed parameter */
#elif ROW == 6
F * restrict r6;                                 /* typedef'd function type */
#elif ROW == 7
int (* restrict * r7)(int);                      /* the inner pointer */
#elif ROW == 8
static int (* const restrict r8)(int);           /* with another qualifier */
#elif ROW == 9
restrict FP r9;                                  /* restrict in the specifiers */
#elif ROW == 10
typedef int (* restrict R10)(int);               /* a typedef */
#elif ROW == 11
struct S11 { int (* restrict m)(int); };         /* struct member */
#elif ROW == 12
union U12 { int i; F * restrict m; };            /* union member */
#elif ROW == 13
FP r13    = (int (* restrict)(int))0;            /* cast */
#elif ROW == 14
unsigned long r14 = sizeof(int (* restrict)(int));   /* sizeof */
#elif ROW == 15
void *r15 = (void *)(int (* restrict[1])(int)){ 0 };  /* compound literal */
#elif ROW == 16
FP r16    = (F * restrict)0;                     /* cast, typedef'd function type */
#elif ROW == 17
int f17(void) { struct { int (* restrict m)(int); } s = { 0 }; return s.m != 0; }   /* block-scope member */
#elif ROW == 18
int f18(int (*fp)(int)) { return _Generic(fp, int (* restrict)(int): 1, default: 0); }   /* _Generic (#263) */
#elif ROW == 19
unsigned long r19 = _Alignof(int (* restrict)(int));   /* _Alignof (#263) */
#elif ROW == 20
int f20(int (*fp)(int)) { return _Generic(fp, F * restrict: 1, default: 0); }   /* _Generic, typedef'd function type */
#elif ROW == 21
unsigned long r21 = _Alignof(F * restrict);      /* _Alignof, typedef'd function type */
#endif
