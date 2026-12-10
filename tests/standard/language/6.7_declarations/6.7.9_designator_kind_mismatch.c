/* 6.7.9_designator_kind_mismatch.c — LANG-6.7.9-11 (#195, #214).
 * Verify=compile-fail, one test per ROW (-DROW=n), each passing only on its
 * error at the designator's line and column. 6.7.9p6: an index designator
 * `[n]` only where the current object is an array; 6.7.9p7: a member
 * designator `.m` only where it is a struct or union. In a designator list the
 * current object is the subobject named so far (6.7.9p17). Before #195/#214
 * every row compiled with no diagnostic. */
struct S { int a, b; };
struct T { int a, b, c; };
struct A { int arr[2]; };
#if ROW == 1
static struct S v = { [0] = 1 };                                /* [n] on a struct, file scope (#195) */
#elif ROW == 2
int main(void) { struct S s = { [0] = 1 }; return s.a; }        /* [n] on a struct, block scope (#195) */
#elif ROW == 3
static struct T v = { .a[0] = 1, 2 };                           /* [n] on an int member, file scope */
#elif ROW == 4
int main(void) { struct T t = { .a[0] = 1, 2 }; return t.a; }   /* [n] on an int member, block scope */
#elif ROW == 5
static struct T v = { .a.x = 1, 2 };                            /* .m on an int member, file scope */
#elif ROW == 6
int main(void) { struct T t = { .a.x = 1, 2 }; return t.a; }    /* .m on an int member, block scope */
#elif ROW == 7
static struct A v = { .arr.y = 1 };                             /* .m on an array member, file scope */
#else
#error "select a row with -DROW=1..7"
#endif
#if ROW == 1 || ROW == 3 || ROW == 5 || ROW == 7
int main(void) { return 0; }
#endif
