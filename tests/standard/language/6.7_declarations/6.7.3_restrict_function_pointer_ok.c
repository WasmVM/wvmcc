/* 6.7.3_restrict_function_pointer_ok.c — LANG-6.7.3-08 controls (#254).
 * Verify=compile, no diagnostic. A restrict-qualified pointer whose referenced
 * type is an object type is valid (6.7.3p2), including a pointer to a pointer
 * to a function and a restrict-qualified object-pointer typedef. */
typedef int *IP;
int x;
int (** restrict ok1)(int);
int * restrict ok2 = &x;
restrict IP ok3;
void ok4(int * restrict a, char * restrict b);
struct OK5 { int * restrict m; int (** restrict n)(int); };
void *ok6 = (int * restrict)0;
unsigned long ok7 = sizeof(int * restrict);
int ok8(void) { int * restrict p = &x; int (** restrict q)(int) = 0; return (p != 0) + (q != 0); }
/* #263: in _Alignof and a _Generic association. Host cc warns that the
 * qualified association is never selected (lvalue conversion); not an error. */
unsigned long ok9 = _Alignof(int * restrict);
int ok10(int *ip) { return _Generic(ip, int * restrict: 1, int *: 0, default: 2); }
