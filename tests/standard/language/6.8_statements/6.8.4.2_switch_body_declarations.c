/* LANG-6.8.4.2-05 (#276) — 6.2.1p4, 6.8.2, 6.8.4.2 (ISO C17): a declaration
 * that is a block item of a switch body is in scope from its declarator to the
 * end of the body, after a case label as well as before the first one. Its
 * initializer runs when execution reaches it in order; a case dispatch that
 * jumps past it does not run it (the 6.8.4.2p7 example). No row reads an
 * object whose initializer was skipped before assigning it. Each row compiles
 * only its own function. Exit: each -DROW=n returns 0 when every value is the
 * one C17 gives (in the comment), else 1. */
#if ROW == 1
static int r1(int x) {          /* after a case label: r1(1)=7 r1(2)=0 */
    int r = 0;
    switch (x) { case 1: r = 1; int y = 6; r += y; break; default: r = 0; }
    return r;
}
#elif ROW == 2
static int r2(int x) {          /* jumped past by case 2: r2(1)=8 r2(2)=2 */
    int r = 0;
    switch (x) { case 1: r = 0; int y = 6; r += y; case 2: y = 2; r += y; }
    return r;
}
#elif ROW == 3
static int r3(int x) {          /* before the first case label: r3(1)=3 r3(2)=0 */
    switch (x) { int t; case 1: t = 3; return t; }
    return 0;
}
#elif ROW == 4
static int calls;
static int side(void) { ++calls; return 4; }
static int r4(int x) {          /* initializer before the first case is not run:
                                   r4(0)=17 r4(5)=9, calls stays 0 */
    int r = 0;
    switch (x) { int i = side(); case 0: i = 17; r = i; break; default: r = 9; }
    return r;
}
#elif ROW == 5
static int r5(int x) {          /* scoped to the body: r5(1)=106 */
    int y = 100, r = 0;
    switch (x) { case 1: r = 0; int y = 6; r += y; }
    return r + y;
}
#endif

int main(void) {
#if ROW == 1
    return (r1(1) == 7 && r1(2) == 0) ? 0 : 1;
#elif ROW == 2
    return (r2(1) == 8 && r2(2) == 2) ? 0 : 1;
#elif ROW == 3
    return (r3(1) == 3 && r3(2) == 0) ? 0 : 1;
#elif ROW == 4
    return (r4(0) == 17 && r4(5) == 9 && calls == 0) ? 0 : 1;
#elif ROW == 5
    return r5(1) == 106 ? 0 : 1;
#else
    return 1;
#endif
}
