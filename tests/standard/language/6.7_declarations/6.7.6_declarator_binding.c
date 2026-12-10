/* LANG-6.7.6-01 — declarators (C17 6.7.6p1,p4–p6): pointer, array, and
 * function declarators combine, and parenthesized declarators bind to the
 * innermost identifier first:
 *   int *a[2]    — array of 2 pointers to int
 *   int (*b)[2]  — pointer to array of 2 ints
 *   int (*f)(void) — pointer to function returning int */

static int x = 11, y = 22;
static int arr2[2] = { 33, 44 };

static int forty(void) { return 40; }
static int fifty(void) { return 50; }

static char m[2][4]    = { "abcd", "rstu" };
static char m3[2][3][4] = { { { 0 } }, { { 0 }, { 0 }, { 20, 21, 22, 23 } } };
typedef char R[2][4];

int main(void) {
    /* Array of pointers: subscript first, then dereference. */
    int *a[2] = { &x, &y };
    if (*a[0] != 11) return 1;
    if (*a[1] != 22) return 2;

    /* Pointer to array: dereference first, then subscript. */
    int (*b)[2] = &arr2;
    if ((*b)[0] != 33) return 3;
    if ((*b)[1] != 44) return 4;

    /* sizeof distinguishes the two shapes. */
    if (sizeof(a) != 2 * sizeof(int *)) return 5;
    if (sizeof(*b) != 2 * sizeof(int)) return 6;

    /* Pointer to function returning int. */
    int (*f)(void) = forty;
    if (f() != 40) return 7;
    if ((*f)() != 40) return 8;

    /* A parenthesized declarator with more than one array suffix. The
     * subscripts read left to right, outermost first, exactly as they do on a
     * plain declarator: `char (*p)[2][4]` points to an array of 2 arrays of 4
     * chars, so `(*p)[1]` is the second row of 4 and `(*p)[1][0]` its first
     * element. The parser threads suffixes after a `)` into the chain in a
     * different order from a plain declarator's, and the type builder used to
     * "correct" both the same way, turning the parenthesized one into
     * `char[4][2]` (#140): a row stride of 2 instead of 4, so `(*p)[1][0]`
     * read m[0][2], and no diagnostic anywhere. */
    char (*p)[2][4] = &m;
    if (sizeof *p != 8) return 9;              /* the whole 2x4           */
    if (sizeof (*p)[0] != 4) return 10;        /* one row                 */
    if (sizeof (*p)[0][0] != 1) return 11;     /* one element             */
    if ((*p)[1][0] != 'r') return 12;          /* second row, first col   */
    if ((*p)[0][3] != 'd') return 13;          /* first row, last col     */
    if ((*p)[1] != &m[1][0]) return 14;        /* row address, not m[0][2] */

    /* The parentheses alone are enough to take the other path; no pointer is
     * needed to show the order. */
    char (q)[2][4];
    if (sizeof q[0] != 4) return 15;

    /* Three dimensions, to show the whole run is kept in order rather than
     * one pair being swapped. */
    char (*t)[2][3][4] = &m3;
    if (sizeof (*t)[0] != 12) return 16;
    if (sizeof (*t)[0][0] != 4) return 17;
    if ((*t)[1][2][3] != 23) return 18;

    /* A pointer to array declared through a typedef never went wrong: the
     * array is declared plainly and only the `*` is added on top. Both
     * spellings must agree. */
    R *tr = &m;
    if (sizeof (*tr)[0] != sizeof (*p)[0]) return 19;
    if ((*tr)[1][0] != (*p)[1][0]) return 20;

    /* Calling through a pointer to function with the explicit `*`. `*f` is a
     * function designator, which converts straight back to a pointer to the
     * function (6.3.2.1p4), so nothing is loaded through the pointer's value.
     * It used to be loaded anyway, and the garbage that came back was table
     * slot 0 (#143) — right by luck while `f` above was the only function
     * pointer here, which is why row 8 never caught it. A second pointer,
     * declared after the first, is what makes the difference observable. */
    int (*g)(void) = fifty;
    if ((*g)() != 50) return 21;
    if ((*f)() + (*g)() != 90) return 22;
    if ((**g)() != 50) return 23;              /* the conversion is idempotent */
    if (*g != fifty || *g == forty) return 24; /* `*g` is the pointer value    */
    int (*h)(void) = *g;                       /* ...and initializes one        */
    if (h() != 50) return 25;
    int (*tbl[2])(void) = { forty, fifty };
    if ((*tbl[1])() != 50) return 26;          /* through an array element     */

    return 0;
}
