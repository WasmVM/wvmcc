/* #220 — 6.6p9: the address of an object with static storage duration is an
 * address constant also when another translation unit defines the object
 * (this one only declares it). Such a pointer used to get the wrong value
 * (0); the defining TU is 6.6_extern_address_tu2.c. The linker fills these
 * in from the object file's reloc.DATASYM section (docs/object-format.md).
 * The checks compare with addresses taken at run time in the defining TU.
 * Verify=exit: 0 on success, otherwise the first failing check's number. */
struct S { int a; long m; };
extern int ev;
extern int arr[4];
extern struct S sv;
int *get_ev(void);
int *get_arr(int i);
long *get_svm(void);

int *gq = &ev;                         /* external linkage pointer */
static int *sq = &ev;                  /* internal linkage pointer */
int *pa1 = &arr[1];                    /* an array element */
static int *pdecay = arr;              /* array-to-pointer decay */
int *pa2 = arr + 2;                    /* pointer arithmetic */
long *psm = &sv.m;                     /* a struct member */
static int *list[2] = { &ev, &arr[3] };    /* inside an aggregate */

int main(void)
{
    static int *lq = &arr[2];          /* block-scope static */
    if (gq != get_ev()) return 1;
    if (sq != get_ev()) return 2;
    if (pa1 != get_arr(1)) return 3;
    if (pdecay != get_arr(0)) return 4;
    if (pa2 != get_arr(2)) return 5;
    if (psm != get_svm()) return 6;
    if (list[0] != get_ev() || list[1] != get_arr(3)) return 7;
    if (lq != get_arr(2)) return 8;
    if (*gq != 5 || *pa1 != 11 || *psm != 42) return 9;
    return 0;
}
