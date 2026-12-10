/* LANG-6.8.4.2-02 (#178) — 6.8.4.2p3/p5: case constants are compared after conversion to the
 * promoted type of the controlling expression. With an `int` controlling
 * expression, 0x100000000LL converts to 0, so it duplicates `case 0`. */
int f(int x) {
    switch (x) {
    case 0: return 1;
    case 0x100000000LL: return 2;
    default: return 0;
    }
}
int main(void) { return f(0) == 1 ? 0 : 1; }
