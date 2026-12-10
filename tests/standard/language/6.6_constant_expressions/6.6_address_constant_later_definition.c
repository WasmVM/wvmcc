/* #227 — 6.6p9: the address of an object with static storage duration is an
 * address constant even when the object's definition comes later in the
 * translation unit (it is declared before the use). Such a pointer used to be
 * left null; a definition before the use and a function defined later (the
 * controls below) already worked.
 * Verify=exit: returns 0 on success, distinct non-zero on the first failed
 * check. */

extern int v;
static int *q = &v;            /* defined later, with an initializer */
int v = 5;

extern int w;
int *t = &w;
int w;                         /* defined later, tentative definition */

extern int a[3];
int *e = &a[1];
int a[3] = {10, 20, 30};       /* an element of an array defined later */

extern int bv;
static struct B { int p : 3; int r : 5; int *q; } b = { 1, -2, &bv };
int bv = 4;                    /* bit-fields beside the address */

int d = 7;
int *pd = &d;                  /* control: defined before the use */

int f(void);
int (*pf)(void) = f;           /* control: function defined later */
int f(void) { return 9; }

int main(void)
{
    if (pd != &d || *pd != 7) return 1;
    if (pf != f || pf() != 9) return 2;
    if (q != &v) return 3;
    if (*q != 5) return 4;
    if (t != &w) return 5;
    w = 6;
    if (*t != 6) return 6;
    if (e != &a[1]) return 7;
    if (*e != 20) return 8;
    if (b.p != 1 || b.r != -2) return 9;
    if (b.q != &bv || *b.q != 4) return 10;
    return 0;
}
