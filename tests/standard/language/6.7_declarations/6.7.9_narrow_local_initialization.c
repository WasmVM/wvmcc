/*
 * 6.7.9p11: a scalar is initialized as by simple assignment, so the value is
 * converted to the object's type (6.3.1.3). #245: an automatic char or short
 * whose address is not taken lives in a Wasm i32 local, and its initializer
 * was stored without being reduced to the type's width (`unsigned char u =
 * 300;` read back 300).
 *
 * Expected values are written as constants; host cc gives the same. The
 * plain char row compares with the cast `(char)200`, which is right for
 * either signedness of char.
 */

int main(int argc, char **argv) {
    (void)argv;
    int k = argc + 298;                 /* 299 at run time (argc is 1) */
    if (k != 299) return 99;

    /* constant initializers */
    unsigned char uc = 300;
    signed char sc = 200;
    char c = 200;
    unsigned short us = 70000;
    short ss = 40000;
    const unsigned char cuc = 300;
    volatile signed char vsc = 200;
    if (uc != 44) return 1;
    if (sc != -56) return 2;
    if (c != (char)200) return 3;
    if (us != 4464) return 4;
    if (ss != -25536) return 5;
    if (cuc != 44) return 6;
    if (vsc != -56) return 7;

    /* values computed at run time */
    unsigned char ucr = k + 1;          /* 300 */
    signed char scr = k - 99;           /* 200 */
    short ssr = k * 200;                /* 59800 */
    unsigned short usr = -k;            /* -299 */
    if (ucr != 44) return 11;
    if (scr != -56) return 12;
    if (ssr != -5736) return 13;
    if (usr != 65237) return 14;

    /* a braced scalar initializer, and a declaration in a for statement */
    unsigned char br = {300};
    if (br != 44) return 21;
    int seen = -1;
    for (unsigned char i = 300; seen < 0; ) seen = i;
    if (seen != 44) return 22;

    /* controls: assignment, an object whose address is taken, a static,
       _Bool, int, and a value already in range */
    unsigned char as; as = 300;
    unsigned char at = 300; unsigned char *pat = &at;
    static unsigned char st = 300;
    _Bool b = 2;
    int i = 300;
    unsigned char ok = 200;
    if (as != 44) return 31;
    if (*pat != 44) return 32;
    if (st != 44) return 33;
    if (b != 1) return 34;
    if (i != 300) return 35;
    if (ok != 200) return 36;
    return 0;
}
