/* LANG-6.7.2.1-01 (#301) — a struct member declared with a typedef-name that
 * is not rewritten to a scalar type has the type the typedef denotes (6.7.8p3),
 * so it occupies at least that type's size and the next member does not
 * overlap it: members have increasing addresses (6.7.2.1p15), a member is
 * aligned for its type (6.2.8p1) and a struct is large enough to hold its
 * members (6.7.2.1p15, p17). The rows check only those C17 relations, not exact
 * sizes or offsets. A member's offset is measured as the distance between the
 * bytes of the object (6.3.2.3p7). Before #301 every such member was 8 bytes
 * with alignment 8. Rows A1-A7 failed before #301; C1-C4 are controls master
 * already got right. Exit code: the number of the first failed row. */

#include <stddef.h>

#define OFF(obj, mem) ((size_t)((char *)&(obj).mem - (char *)&(obj)))

typedef int A3[3];
typedef struct { int a[5]; } T20;
typedef long long L3[3];

struct S1 { A3 m; };
struct S2 { A3 m; int k; };
struct S3 { T20 m; int k; };
struct S4 { A3 m[2]; char c; };
struct S5 { char c; L3 m; };
struct S2 gs = { { 1, 2, 3 }, 7 };      /* A6: a static initializer */
struct S3 g3;
struct S4 g4;
struct S5 g5;

typedef struct N N;
struct N { N *next; int v; };           /* C3: a pointer to the struct itself */
struct S6 { A3 *p; char c; };           /* C4: a pointer to the typedef */

static int a2(void) {                   /* s.m[2] does not overwrite s.k */
    struct S2 s;
    s.k = 5;
    s.m[2] = 9;
    return OFF(s, k) >= sizeof(A3) && s.k == 5;
}
static int a5(void) {                   /* block scope */
    typedef int A[3];
    struct S { A m; int k; } s;
    s.k = 5;
    s.m[2] = 9;
    return OFF(s, k) >= sizeof(A) && s.k == 5;
}

int main(void) {
    if (!(sizeof(struct S1) >= sizeof(A3))) return 1;
    if (!a2()) return 2;
    if (!(OFF(g3, k) >= sizeof(T20))) return 3;
    if (!(OFF(g4, c) >= 2 * sizeof(A3))) return 4;
    if (!a5()) return 5;
    if (!(gs.k == 7 && gs.m[2] == 3)) return 6;
    if (!(OFF(g5, m) % _Alignof(L3) == 0
          && sizeof(struct S5) >= OFF(g5, m) + sizeof(L3))) return 7;
    { struct S1 s; if (sizeof s.m != sizeof(A3)) return 11; }
    { A3 a; if (sizeof a != 3 * sizeof(int)) return 12; }
    if (!(sizeof(struct N) >= sizeof(N *) + sizeof(int))) return 13;
    if (!(sizeof(struct S6) >= sizeof(A3 *) + 1)) return 14;
    return 0;
}
