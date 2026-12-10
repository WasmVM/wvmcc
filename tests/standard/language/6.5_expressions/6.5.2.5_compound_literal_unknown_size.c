/* 6.5.2.5_compound_literal_unknown_size.c — LANG-6.5.2.5-01 (#232).
 * Verify=run, exit 0. A compound literal of an array of unknown size is
 * completed from its initializer as a declaration's is (6.5.2.5p3, 6.7.9p22):
 * the largest index initialized plus one, following designators (p17), brace
 * elision for aggregate elements (p20) and a string literal in braces (p14).
 * Each row returns its own code; the expected values are host cc's. Before
 * #232 the size was the number of top-level clauses: rows 1-9, 11 and 12
 * failed (rows 6, 8 and 9 stopped with "length too long" at run time);
 * rows 10 and 13 are controls. */
struct S { int a, b; };

/* File scope: static storage (6.5.2.5p5). */
static int *g1 = (int[]){ [5] = 9 };
static int *g2 = (int[]){ 1, [3] = 4, 5 };

int main(void)
{
    /* Block scope. */
    if (sizeof((int[]){ [5] = 1 }) != 6 * sizeof(int)) return 1;              /* R1 */
    if (sizeof((int[]){ [2] = 1, 2, [0] = 3 }) != 4 * sizeof(int)) return 2;  /* R2 */
    if (sizeof((struct S[]){ 1, 2, 3, 4 }) != 2 * sizeof(struct S)) return 3; /* R3 */
    if (sizeof((int[][2]){ 1, 2, 3 }) != 4 * sizeof(int)) return 4;           /* R4 */
    if (sizeof((char[]){ "abc" }) != 4) return 5;                             /* R5 */
    {   int *p = (int[]){ [5] = 9 };                                          /* R6 */
        if (p[5] != 9 || p[0] != 0) return 6; }
    if (sizeof((char[]){ "abc" "de" }) != 6) return 7;                        /* R7 */
    {   struct S *p = (struct S[]){ [2].b = 7, 8 };                           /* R8 */
        if (sizeof((struct S[]){ [2].b = 7, 8 }) != 4 * sizeof(struct S)
            || p[2].b != 7 || p[3].a != 8 || p[3].b != 0) return 8; }
    {   int *p = (int[]){ 1, [3] = 4, 5 };                                    /* R9 */
        if (p[0] != 1 || p[1] != 0 || p[3] != 4 || p[4] != 5) return 9; }
    if (sizeof((int[]){ 1, 2, 3 }) != 3 * sizeof(int)) return 10;             /* R10 control */
    /* File scope. */
    if (g1[5] != 9 || g1[0] != 0) return 11;                                  /* R11 */
    if (g2[0] != 1 || g2[1] != 0 || g2[3] != 4 || g2[4] != 5) return 12;      /* R12 */
    if (sizeof((char[]){ 1, 2 }) != 2) return 13;                             /* R13 control */
    return 0;
}
