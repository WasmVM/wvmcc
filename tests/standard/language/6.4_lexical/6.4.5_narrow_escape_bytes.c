/* LANG-6.4.4.4-01, LANG-6.4.5-01 (#168) — an octal or hexadecimal escape in
 * an unprefixed or u8 literal specifies one byte (6.4.4.4p6-p9), not a code
 * point to be UTF-8 encoded; a UCN still becomes its UTF-8 sequence. Each
 * group sets one bit of the exit code when it is wrong: 1 string bytes,
 * 2 sizeof, 4 character constants, 8 u8 literal. */
int main(void)
{
    int bad = 0;
    const char s[] = "\xff\101\377";
    if ((unsigned char)s[0] != 0xff || s[1] != 'A' || (unsigned char)s[2] != 0xff || s[3] != 0)
        bad |= 1;
    if (sizeof s != 4 || sizeof "\x80" != 2)
        bad |= 2;
    if ('\xff' != -1 || '\377' != -1 || '\x7f' != 127)   /* char is signed in wvmcc */
        bad |= 4;
    const char u8s[] = u8"\xe9\u00e9";
    if (sizeof u8s != 4 || (unsigned char)u8s[0] != 0xe9
        || (unsigned char)u8s[1] != 0xc3 || (unsigned char)u8s[2] != 0xa9)
        bad |= 8;
    return bad;
}
