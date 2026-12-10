/* 6.6_thread_local_address_constant.c — LANG-6.6-06 (#265).
 * Verify=compile-fail, one test per ROW (-DROW=n); each row is one error.
 * An address constant points to an object of static storage duration (6.6p9);
 * a _Thread_local object has thread storage duration (6.2.4p4), so its
 * address, directly or through `.` and `[ ]`, and a _Thread_local array's
 * decay are not constant expressions in a file-scope initializer (6.7.9p4).
 * Each row is reported where host cc reports it.
 * Controls: 6.6_thread_local_address_constant_controls.c. */
_Thread_local int tls;
_Thread_local int ta[4];
struct T { int a; int b; int arr[2]; };
_Thread_local struct T ts;
extern _Thread_local int etls;
#if ROW == 1
int *p = &tls;
#elif ROW == 2
int *p = &ts.b;
#elif ROW == 3
int *p = &ta[1];
#elif ROW == 4
int *p = ta;
#elif ROW == 5
int *p = ta + 1;
#elif ROW == 6
char *p = (char *)&tls;
#elif ROW == 7
int *pa[2] = { 0, &tls };
#elif ROW == 8
struct { int *q; } s = { &tls };
#elif ROW == 9
int *p = &etls;
#elif ROW == 10
_Thread_local int *p = &tls;
#elif ROW == 11
int *p = ts.arr;
#elif ROW == 12
int *p = &ts.arr[1];
#else
#error "select a row with -DROW=1..12"
#endif
