/* 6.7.9_designator_index_in_range.c — LANG-6.7.9-11 (#184). Verify=exit.
 * Index designators within their array's bounds still compile and place their
 * values (6.7.9p6, p17), at file scope and at block scope. R4-R6 guard the
 * #184 check's position tracking: the braced list is checked against the
 * member it initializes, `b` (int[8]), where index 5 is valid, not against
 * `a` (int[2]). One row per line. */
struct S { int a; int arr[4]; };
struct T { int a[2]; int b[8]; };

static struct S f1 = { .arr[3] = 5 };                              /* R1 */
static struct S f2[2] = { [1].arr[0] = 6 };                        /* R2 */
static struct T f4 = { { 1, 2 }, { [5] = 3 } };                    /* R4 */

int main(void) {
    if (f1.arr[3] != 5) return 1;                                                   /* R1 */
    if (f2[1].arr[0] != 6) return 2;                                                /* R2 */
    { struct S t = { .arr[3] = 7 }; if (t.arr[3] != 7) return 3; }                  /* R3 */
    { struct S u[2] = { [1].arr[0] = 8 }; if (u[1].arr[0] != 8) return 7; }         /* R7 */
    if (f4.a[1] != 2 || f4.b[5] != 3) return 4;                                     /* R4 */
    { struct T t = { 1, 2, { [5] = 3 } }; if (t.a[1] != 2 || t.b[5] != 3) return 5; }   /* R5 */
    { struct T t = { .a = { 1 }, { [7] = 4 } }; if (t.a[0] != 1 || t.b[7] != 4) return 6; } /* R6 */
    return 0;
}
