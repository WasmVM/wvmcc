/* LANG-6.8.6.1-05 controls (#275): a switch with no goto into it, Duff's
 * device (case labels inside a do-while, #167), and goto into a while body.
 * Exit 0 when every value is C17's, else the failing check. */
static int plain(int x) { int r = 0; switch (x) { case 1: r = 1; break; case 2: r = 5; break; default: r = 9; } return r; }
static void copy(char *to, const char *from, int count) {
    int n = (count + 7) / 8;
    switch (count % 8) {
    case 0: do { *to++ = *from++;
    case 7:      *to++ = *from++;
    case 6:      *to++ = *from++;
    case 5:      *to++ = *from++;
    case 4:      *to++ = *from++;
    case 3:      *to++ = *from++;
    case 2:      *to++ = *from++;
    case 1:      *to++ = *from++;
            } while (--n > 0);
    }
}
static int intowhile(int x) { int r = 0, i = 0; if (x) goto in; while (i < 3) { in: r += 4; i++; if (r >= 8) break; } return r; }
int main(void) {
    if (plain(2) != 5 || plain(7) != 9) return 1;
    char a[12] = "hello world", b[12] = {0};
    copy(b, a, 11);
    for (int i = 0; i < 11; i++) if (a[i] != b[i]) return 2;
    if (intowhile(1) != 8) return 3;
    return 0;
}
