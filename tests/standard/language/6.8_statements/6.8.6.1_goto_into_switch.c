/* LANG-6.8.6.1-05 (#275) — 6.8.6.1p1,p2 and 6.8.4.2p4 (ISO C17): a goto may
 * jump into a switch body; the controlling expression is then not evaluated,
 * and execution continues at the label as in any other statement. Exit: each
 * -DROW=n returns 0 when its value is the one C17 gives (in the comment),
 * else 1. */
static int g1(int x) {          /* into case 2's statement, then break: 20 */
    int r = 0;
    if (x > 5) goto in;
    switch (x) { case 1: r = 10; break; case 2: in: r += 20; break; }
    return r;
}
static int g2(int x) {          /* between case labels inside the switch: 3 */
    int r = 0;
    switch (x) { case 1: r = 1; goto two; case 2: two: r += 2; break; case 3: r = 30; }
    return r;
}
static int g4(int x) {          /* into the middle of a case, fall through: 7 */
    int r = 0;
    if (x == 0) goto mid;
    switch (x) { case 1: r = 100; mid: r += 3; case 3: r += 4; break; default: r = 50; }
    return r;
}
static int g5(int x) {          /* into a for body under a case: init skipped, 2 */
    int r = 0, i = 5;
    if (x < 0) goto inloop;
    switch (x) { case 1: for (i = 0; i < 3; i++) { inloop: r += 2; } break; }
    return r;
}
static int g6(int x) {          /* into default: 9 */
    int r = 1;
    if (x > 100) goto d;
    switch (x) { case 1: r = 2; break; default: d: r = 9; }
    return r;
}
static int g7(int x) {          /* backward, from after the switch: 12 */
    int r = 0, again = 1;
    switch (x) { case 1: back: r += 4; break; case 2: r = 50; break; }
    if (again) { again = 0; r += 4; goto back; }
    return r;
}
static int duff(void) {         /* goto into Duff's device at case 3: copies "abc" */
    char a[9] = "abcdefgh", b[9] = {0};
    char *to = b;
    const char *from = a;
    int n = 1, count = 8;
    goto c3;
    switch (count % 8) {
    case 0: do { *to++ = *from++;
    case 7:      *to++ = *from++;
    case 6:      *to++ = *from++;
    case 5:      *to++ = *from++;
    case 4:      *to++ = *from++;
    case 3: c3:  *to++ = *from++;
    case 2:      *to++ = *from++;
    case 1:      *to++ = *from++;
            } while (--n > 0);
    }
    return b[0] == 'a' && b[1] == 'b' && b[2] == 'c' && b[3] == 0;
}

int main(void) {
#if ROW == 1
    return g1(9) == 20 ? 0 : 1;
#elif ROW == 2
    return g2(1) == 3 ? 0 : 1;
#elif ROW == 3
    return g4(0) == 7 ? 0 : 1;
#elif ROW == 4
    return g5(-1) == 2 ? 0 : 1;
#elif ROW == 5
    return g6(200) == 9 ? 0 : 1;
#elif ROW == 6
    return g7(1) == 12 ? 0 : 1;
#elif ROW == 7
    return duff() ? 0 : 1;
#else
    return 1;
#endif
}
