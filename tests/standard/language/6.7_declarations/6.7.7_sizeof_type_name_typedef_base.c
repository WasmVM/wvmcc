/* LANG-6.7.7-01 (#301) — `sizeof` of a type name whose base is a typedef-name
 * that is not rewritten to a scalar type (an array, pointer or struct
 * typedef): `T[2]` is an array of 2 T (6.7.7p2, 6.7.8p3, 6.7.6.2p3), and its
 * size is twice T's (6.5.3.4p2, p4). Rows A1-A9 gave 0 before #301; C1-C4 are
 * controls master already got right. Exit code: the number of the first failed
 * row. */

typedef int T4[4];
typedef int *P;
typedef struct { int a, b; } S2;
typedef int TS;
typedef double TD;

int g = sizeof(T4[2]);                 /* A8: a file-scope initializer */

static int a1(void) { return (int)sizeof(T4[2]); }                 /* file scope */
static int a2(void) { typedef int T[4]; return (int)sizeof(T[2]); } /* block scope */
static int a3(int n) { typedef int T[n]; return (int)sizeof(T[2]); } /* VLA typedef */
static int a4(int n) {                  /* the typedef's bound, not n at the sizeof */
    typedef int T[n];
    n += 3;
    return (int)sizeof(T[2]);
}
static int a5(void) { return (int)sizeof(P[2]); }
static int a6(void) { return (int)sizeof(S2[2]); }
static int a7(void) { typedef char T4[3]; return (int)sizeof(T4[2]); } /* shadows T4 */
static int a9(void) { static int s = sizeof(T4[2]); return s; }     /* block static */

static int c1(void) { T4 a[2]; return (int)sizeof a; }
static int c2(void) { return (int)sizeof(TS[2]); }
static int c3(void) { return (int)sizeof(TD[2]); }
static int c4(void) { return (int)sizeof(S2); }

int main(void) {
    if (a1() != 32) return 1;
    if (a2() != 32) return 2;
    if (a3(3) != 24) return 3;
    if (a4(3) != 24) return 4;
    if (a5() != 16) return 5;
    if (a6() != 2 * (int)sizeof(S2)) return 6;
    if (a7() != 6) return 7;
    if (g != 32) return 8;
    if (a9() != 32) return 9;
    if (c1() != 32) return 11;
    if (c2() != 8) return 12;
    if (c3() != 16) return 13;
    if (!(c4() >= 2 * (int)sizeof(int))) return 14;
    return 0;
}
