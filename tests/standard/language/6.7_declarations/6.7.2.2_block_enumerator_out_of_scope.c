/* #173 (Owner 2026-10-26) — a block's enumerator is not visible after the
 * block ends (C17 6.2.1p4), so this use of B is an undeclared identifier and a
 * conforming compiler must reject the TU. Before #173 wvmcc compiled it and
 * main returned 7. */
int main(void) {
    { enum { B = 7 }; (void)B; }
    return B;
}
