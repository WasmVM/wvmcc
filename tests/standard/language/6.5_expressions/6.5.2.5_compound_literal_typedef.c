/* 6.5.2.5_compound_literal_typedef.c — LANG-6.5.2.5-01 (#236).
 * Verify=run, exit 0. A compound literal whose type name is a typedef-name
 * has the typedef's type (6.5.2.5p3, 6.7.8p3): an array of unknown size,
 * completed from the literal's own list each time (6.7.9p22), a complete
 * array, a struct, and an array of the typedef'd struct; at block and file
 * scope and with a block-scope typedef. Each row returns its own code; the
 * expected values are host cc's. Before #236 rows 1-8 failed (size 0, wrong
 * values); rows 9-10 are controls. */
typedef int T[];
typedef int T3[3];
typedef struct { int a, b; } P;
typedef int I;

static int *g1 = (T){ 1, 2, 7 };
static int *g2 = (T3){ 1, 2, 7 };

int main(void)
{
    if (sizeof((T){ 1, 2 }) != 2 * sizeof(int)) return 1;                   /* R1 */
    if (sizeof((T){ 1, 2, 3 }) != 3 * sizeof(int)) return 2;                /* R2: completed anew */
    {   int *p = (T){ 1, 2, 7 }; if (p[2] != 7) return 3; }                  /* R3 */
    {   int *p = (T3){ 1, 2, 7 };                                            /* R4 */
        if (sizeof((T3){ 1 }) != 3 * sizeof(int) || p[2] != 7) return 4; }
    {   P *p = &(P){ 3, 4 };                                                 /* R5 */
        if (sizeof((P){ 1, 2 }) != sizeof(P) || p->a != 3 || p->b != 4) return 5; }
    {   P *p = (P[]){ { 1, 2 }, { 3, 4 } };                                  /* R6 */
        if (sizeof((P[]){ { 1, 2 }, { 3, 4 } }) != 2 * sizeof(P) || p[1].a != 3 || p[1].b != 4) return 6; }
    if (g1[2] != 7 || g2[2] != 7) return 7;                                  /* R7: file scope */
    {   typedef int L[];                                                     /* R8: block typedef */
        int *p = (L){ 5, 6, 9 };
        if (sizeof((L){ 5, 6, 9 }) != 3 * sizeof(int) || p[2] != 9) return 8; }
    {   int *p = (I[]){ 5, 6 }; if (p[1] != 6) return 9; }                   /* R9 control */
    {   T a = { 1, 2 }; T b = { 1, 2, 3 };                                   /* R10 control */
        if (sizeof a != 2 * sizeof(int) || sizeof b != 3 * sizeof(int) || b[2] != 3) return 10; }
    return 0;
}
