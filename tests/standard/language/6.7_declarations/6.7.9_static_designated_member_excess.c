/* 6.7.9_static_designated_member_excess.c — LANG-6.7.9-11 (#242).
 * Verify=compile-fail, one test per ROW (-DROW=n). 6.7.9p2: no initializer
 * shall provide a value for an object not contained in the entity being
 * initialized. Each row is a file-scope initializer whose braced list for a
 * member, reached by a designator or by position, has a value left over; it
 * passes only on one error at the first such value's line and column. Before
 * #242 every row compiled with no error. Rows 17 and 18 are without
 * designators: nested arrays had no excess check at file scope. */
struct In { int x, y; };
struct Out { struct In in; };
union U { int a; float b; };
struct OU { union U u; int z; };
struct OA { int a[2]; int z; };
struct Deep { struct Out o; };
struct OS { struct In arr[2]; };
struct CIn { const struct In in; };
typedef struct In In_t;
struct TIn { In_t in; };
#if ROW == 1
static struct Out v = { .in = { 1, 2, 3 } };                         /* struct member */
#elif ROW == 2
static struct OU v = { .u = { 1, 2 } };                              /* union member */
#elif ROW == 3
static struct OA v = { .a = { 1, 2, 3 } };                           /* array member */
#elif ROW == 4
static struct Deep v = { .o.in = { 1, 2, 3 } };                      /* designator list */
#elif ROW == 5
static struct Deep v = { .o = { .in = { 1, 2, 3 } } };               /* nested braces */
#elif ROW == 6
static struct Out v = { .in = { .y = 2, 3 } };                       /* after a designator inside */
#elif ROW == 7
static struct OS v = { .arr[1] = { 1, 2, 3 } };                      /* .m[i] */
#elif ROW == 8
static struct OS v = { .arr = { { 1, 2 }, { 3, 4 }, { 5, 6 } } };    /* array of structs */
#elif ROW == 9
static struct OU v = { .u = { .b = 1.0f, 2 } };                      /* union, after a designator */
#elif ROW == 10
static struct OA v = { .a = { [1] = 1, 2 } };                        /* array, after [k] */
#elif ROW == 11
static struct In v = { .x = { 1, 2 } };                              /* scalar member */
#elif ROW == 12
static struct Out v = { .in = { 1, 2, 3, 4 } };                      /* only the first is reported */
#elif ROW == 13
static struct Deep v = { .o = { .in = { 1, 2 }, 3 } };               /* left over in the middle */
#elif ROW == 14
struct Out v = { .in = { 1, 2, 3 } };                                /* external linkage */
#elif ROW == 15
static struct TIn v = { .in = { 1, 2, 3 } };                         /* typedef-named member */
#elif ROW == 16
static struct CIn v = { .in = { 1, 2, 3 } };                         /* const member */
#elif ROW == 17
static struct OA v = { { 1, 2, 3 } };                                /* array member, no designator */
#elif ROW == 18
static int v[1][2] = { [0] = { 1, 2, 3 } };                          /* nested array */
#else
#error "select a row with -DROW=1..18"
#endif
int main(void) { return 0; }
