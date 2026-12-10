/* 6.7.2.1_empty_and_zero_size_members.c — LANG-6.7.2.1-14 (#218).
 * Verify=compile-fail, one test per ROW (-DROW=n). A struct or union needs a
 * struct-declaration-list (6.7.2.1p1): an empty one is an error at its
 * keyword. A member's constant array size shall be greater than zero
 * (6.7.6.2p1), as an object's: zero and negative sizes are errors at the
 * size, reported once however many declarations name the struct. Positions
 * are host cc's (-pedantic-errors). Before #218 every row compiled. */
#if ROW == 1
struct E {};                                        /* empty struct */
#elif ROW == 2
union U {};                                         /* empty union */
#elif ROW == 3
int f(void) { struct { } e; (void)e; return 0; }    /* block scope */
#elif ROW == 4
struct A { int z; int a[0]; };                      /* zero-size member */
struct A x, y;
#elif ROW == 5
struct B { int a[-1]; int z; };                     /* negative size */
#elif ROW == 6
int g(void) { struct C { int a[-1]; } v; (void)v; return 0; }   /* block scope */
#elif ROW == 7
struct D { int n; struct { int q[0]; } in; };       /* nested member */
#else
#error "select a row with -DROW=1..7"
#endif
int main(void) { return 0; }
