/* LANG-6.7.2.2-02 (#293) — 6.7.2.2p2: an enumerator's value shall be an
 * integer constant expression, in a block as at file scope. Each row must be
 * rejected with exactly one error, at the value. */
int f(int n) {
#if ROW == 1
    enum { E = n };
#elif ROW == 2
    enum { E = 1.5 > 1.0 };
#endif
    return E;
}
