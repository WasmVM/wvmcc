/* 6.7.9_static_initializer_location.c — LANG-6.7.9-11 (#213).
 * Verify=compile-fail, one test per ROW (-DROW=n). File-scope initializer
 * diagnostics are located at the offending value, at host cc's line and
 * column, and reported once. Before #213 these were at 0:0, and rows 1, 2, 6,
 * 9 and 10 were also reported a second (and third) time at the declarator. */
struct In { int x, y; };
struct Out { struct In in; int z; };
struct T3 { int a, b, c; };
union U { int i; char c; };
union UI { int a; struct In in; };
#if ROW == 1
static struct T3 v = { 1, 2, 3, 4 };            /* struct, a fourth value */
#elif ROW == 2
static struct T3 v = { .b = 2, 3, 4 };          /* struct, after a designator */
#elif ROW == 3
static struct Out v = { { 1, 2, 3 }, 4 };       /* inside a nested struct */
#elif ROW == 4
static union U v = { 1, 2 };                    /* union, a second value */
#elif ROW == 5
static int v[2] = { 1, 2, 3 };                  /* array */
#elif ROW == 6
static int v = { 1, 2 };                        /* scalar, a second value */
#elif ROW == 7
static struct T3 v = 5;                         /* struct from a scalar */
#elif ROW == 8
static int v = { { 1 } };                       /* scalar, nested braces */
#elif ROW == 9
static union UI v = { .in.x = 1, 2, 3 };        /* union, past the chain's member */
#elif ROW == 10
static union U v = { .c = 2, 3 };               /* union, after its last member */
#else
#error "select a row with -DROW=1..10"
#endif
int main(void) { return 0; }
