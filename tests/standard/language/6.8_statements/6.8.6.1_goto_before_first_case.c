/* LANG-6.8.6.1-05 (#278) — 6.8.6.1p1,p2 and 6.8.4.2 (ISO C17): a goto may
 * jump to a label in the statements of a switch body that come before its
 * first case label. The controlling expression is then not evaluated, and
 * execution falls through into the case segments as written; case dispatch
 * never reaches those statements. Exit: each -DROW=n returns 0 when every
 * value is the one C17 gives (in the comment), else 1. */
static int p1(int x) {          /* before case 1, falls through: p1(9)=6 p1(1)=1 p1(1000)=10 */
    int r = 0;
    if (x > 5 && x < 100) goto pre;
    switch (x) { pre: r = 5; case 1: r += 1; break; case 1000: r += 10; break; }
    return r;
}
static int p2(int x) {          /* nested in a block before case 3: p2(7)=5 p2(3)=3 p2(1)=50 */
    int r = 0;
    if (x > 5) goto in;
    switch (x) { { r = 100; in: r += 2; } case 3: r += 3; break; default: r = 50; }
    return r;
}
static int p3(int x) {          /* backward from after the switch: p3(1)=6 p3(2)=5 */
    int r = 0, again = 1;
    switch (x) { back: r += 4; case 1: r += 1; break; }
    if (again) { again = 0; goto back; }
    return r;
}

int main(void) {
#if ROW == 1
    return (p1(9) == 6 && p1(1) == 1 && p1(1000) == 10) ? 0 : 1;
#elif ROW == 2
    return (p2(7) == 5 && p2(3) == 3 && p2(1) == 50) ? 0 : 1;
#elif ROW == 3
    return (p3(1) == 6 && p3(2) == 5) ? 0 : 1;
#else
    return 1;
#endif
}
