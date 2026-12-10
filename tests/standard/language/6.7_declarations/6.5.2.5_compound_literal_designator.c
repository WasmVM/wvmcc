/* 6.5.2.5_compound_literal_designator.c — LANG-6.7.9-11 (#226).
 * Verify=compile-fail, one test per ROW (-DROW=n), each passing only on its
 * error at host cc's line and column, reported once. A compound literal's
 * initializer list has the designator constraints of 6.7.9 (6.5.2.5p3):
 * a member designator names a member of the current object (p7), an index
 * designator is for an array and is in range (p6). Before #226 every row
 * compiled with no diagnostic. */
struct In { int x, y; };
struct N { struct In in; int z; };
#if ROW == 1
int main(void) { struct In *p = &(struct In){ .zz = 1 }; return p->x; }            /* unknown member */
#elif ROW == 2
int main(void) { struct N v = (struct N){ .in.zz = 3 }; return v.z; }               /* in a chain */
#elif ROW == 3
int main(void) { struct N v = (struct N){ .in = { .zz = 3 } }; return v.z; }        /* in nested braces */
#elif ROW == 4
int main(void) { struct In *q = (struct In[2]){ [0].zz = 1 }; return q->x; }        /* after an index */
#elif ROW == 5
static struct In *gp = &(struct In){ .zz = 1 };                                     /* file scope */
#elif ROW == 6
int main(void) { struct In *p = &(struct In){ [0] = 1 }; return p->x; }             /* [n] on a struct */
#elif ROW == 7
int main(void) { struct N v = (struct N){ .z.x = 1 }; return v.z; }                 /* .m on an int */
#elif ROW == 8
int main(void) { int *p = (int[2]){ [5] = 1 }; return p[0]; }                       /* index out of range */
#elif ROW == 9
int main(void) { int *p = (int[2]){ [-1] = 1 }; return p[0]; }                      /* negative index */
#else
#error "select a row with -DROW=1..9"
#endif
#if ROW == 5
int main(void) { return gp->x; }
#endif
