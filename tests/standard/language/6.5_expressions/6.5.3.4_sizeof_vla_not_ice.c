/* LANG-6.5.3.4-04 (#293) — 6.6p6: `sizeof` of a VLA is not an integer
 * constant expression, so it cannot be used where one is required. Each row
 * must be rejected with exactly one error. */
int f(int n) {
    int a[n];
#if ROW == 1
    _Static_assert(sizeof a == 12, "vla");
#elif ROW == 2
    switch (n) { case sizeof a: return 1; }
#elif ROW == 3
    enum { E = sizeof a };
#endif
    return (int)sizeof a;
}
