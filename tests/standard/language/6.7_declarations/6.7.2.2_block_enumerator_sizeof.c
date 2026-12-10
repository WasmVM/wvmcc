/* 6.7.2.2_block_enumerator_sizeof.c — LANG-6.7.2.2-04 (#267). Verify=run, exit 0.
 * `sizeof expr` is an integer constant expression (6.6p6), so it may be an
 * enumerator's value (6.7.2.2p2). Inside a function such an enumerator used
 * to get the running value (0 here) instead, with no diagnostic. R1 is the
 * issue's case; R2 is a control (`sizeof(type)`), which was right before
 * #267. The values are host cc's. */
int main(void)
{
    int x;
    enum { E = sizeof x * 3 };       /* R1: sizeof of an object */
    enum { T = sizeof(int) * 3 };    /* R2: sizeof of a type name */
    if (E != 12) return 1;
    if (T != 12) return 2;
    (void)x;
    return 0;
}
