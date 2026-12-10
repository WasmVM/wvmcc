/* 6.5.2.5_compound_literal_static_elision.c — LANG-6.7.9-10 (#247).
 * Verify=run, exit 0. A compound literal outside the body of a function has
 * static storage duration (6.5.2.5p5); its list is applied with brace elision
 * as a declaration's is (6.5.2.5p3, 6.7.9p20): a subaggregate whose
 * initializer does not begin with a left brace takes only as many values as it
 * has members or elements. Each row returns its own code; the expected values
 * are host cc's. Before #247 rows 1-5 failed (the elided elements were 0);
 * rows 6-11 are controls: the same literals fully braced, and the equivalent
 * declarations. */
struct S { int a, b; };
struct A { int v[2]; int w; };
struct N { struct A a; struct S s[2]; };
struct P { struct S *p; int k; };

static struct S *g1 = (struct S[2]){ 1, 2, 3 };                   /* R1 array of struct */
static struct A *g2 = &(struct A){ 1, 2, 3 };                     /* R2 struct with an array */
static struct N *g3 = &(struct N){ 1, 2, 3, 4, 5, 6 };            /* R3 nested */
static struct S *g4 = (struct S[]){ 1, 2, 3 };                    /* R4 unknown size */
static struct P *g5 = &(struct P){ (struct S[2]){ 1, 2, 3 }, 4 }; /* R5 literal in a literal */

static struct S *c1 = (struct S[2]){ { 1, 2 }, { 3 } };                    /* R6 */
static struct A *c2 = &(struct A){ { 1, 2 }, 3 };                          /* R7 */
static struct N *c3 = &(struct N){ { { 1, 2 }, 3 }, { { 4, 5 }, { 6 } } }; /* R8 */
static struct S d1[2] = { 1, 2, 3 };                                       /* R9 */
static struct A d2 = { 1, 2, 3 };                                          /* R10 */
static struct N d3 = { 1, 2, 3, 4, 5, 6 };                                 /* R11 */

static int s1(const struct S *p) { return p[0].a == 1 && p[0].b == 2 && p[1].a == 3 && p[1].b == 0; }
static int s2(const struct A *p) { return p->v[0] == 1 && p->v[1] == 2 && p->w == 3; }
static int s3(const struct N *p) {
    return s2(&p->a) && p->s[0].a == 4 && p->s[0].b == 5 && p->s[1].a == 6 && p->s[1].b == 0;
}

int main(void)
{
    if (!s1(g1)) return 1;
    if (!s2(g2)) return 2;
    if (!s3(g3)) return 3;
    if (!s1(g4)) return 4;
    if (!s1(g5->p) || g5->k != 4) return 5;
    if (!s1(c1)) return 6;
    if (!s2(c2)) return 7;
    if (!s3(c3)) return 8;
    if (!s1(d1)) return 9;
    if (!s2(&d2)) return 10;
    if (!s3(&d3)) return 11;
    return 0;
}
