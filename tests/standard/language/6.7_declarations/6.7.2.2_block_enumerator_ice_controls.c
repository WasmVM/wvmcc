/* LANG-6.7.2.2-04 (#267, #293) — controls for the block-scope check that an
 * enumerator's value is an integer constant expression (6.7.2.2p2): each value
 * here is one, so the block compiles and keeps these values. That includes
 * `sizeof` of a VLA's element, whose type has a constant size (6.6p6). The
 * values are host cc's. Exit code: the number of the first failed check. */
enum { G = 4 };

static int f(int n) {
    int x;
    int a[n];
    enum { A = sizeof x * 3, B, C = sizeof(int[2]), D = G + C, E = (int)2.5,
           F = _Alignof(double), H = sizeof a[0], I = sizeof(char[3][5]) };
    (void)x;
    a[0] = 0;
    if (A != 12 || B != 13) return 1;
    if (C != 8 || D != 12) return 2;
    if (E != 2 || F != 8) return 3;
    if (H != 4 || I != 15) return 4;
    return a[0];
}

int main(void) { return f(3); }
