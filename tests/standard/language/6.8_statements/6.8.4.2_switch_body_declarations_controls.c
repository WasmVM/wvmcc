/* LANG-6.8.4.2-05 control (#276): a declaration in a braced block under a case
 * label, which already worked. Exit 0 when every value is C17's, else 1. */
static int c1(int x) {          /* c1(1)=7 c1(2)=0 */
    int r = 0;
    switch (x) { case 1: { r = 1; int y = 6; r += y; } break; default: r = 0; }
    return r;
}
int main(void) { return (c1(1) == 7 && c1(2) == 0) ? 0 : 1; }
