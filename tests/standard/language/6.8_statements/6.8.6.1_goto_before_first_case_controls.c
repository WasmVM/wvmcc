/* LANG-6.8.6.1-05 control (#278): with no goto into it, a statement before a
 * switch's first case label is never executed. Exit 0 when every value is
 * C17's, else 1. */
static int c1(int x) {          /* c1(1)=1 c1(2)=0 */
    int r = 0;
    switch (x) { r = 99; case 1: r += 1; }
    return r;
}
int main(void) { return (c1(1) == 1 && c1(2) == 0) ? 0 : 1; }
