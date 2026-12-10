/* LANG-6.4.4.4-01/-05, LANG-6.4.5-01 (#168) — run-time values of wide
 * character constants and u""/U""/L"" string literals (ISO C17 6.4.4.4p11,
 * 6.4.5p6). wvmcc encodes u"" as UTF-16, U"" and L"" as UTF-32 (wchar_t is a
 * 32-bit int), see docs/spec.md. Each group sets one bit of the exit code when
 * it is wrong: 1 char constants, 2 u"", 4 U"", 8 L"", 16 sizeof/counts,
 * 32 concatenation, 64 static/file-scope arrays. */
#include <uchar.h>
#include <stddef.h>

static const char16_t g16[] = u"\u00e9\U0001F600";
static const char32_t g32[] = U"A\U0001F600";

int main(void)
{
    int bad = 0;

    /* character constants: value is the code unit, type per prefix */
    if (L'\x1234' != 0x1234 || u'\u00e9' != 0xe9 || U'\U0001F600' != 0x1F600
        || L'A' != 65 || u'\n' != 10 || U'\xffffffff' != 0xffffffffu)
        bad |= 1;
    if (sizeof u'x' != 2 || sizeof U'x' != 4 || sizeof L'x' != sizeof(int))
        bad |= 1;
    if (u'\xffff' != 0xffff)            /* char16_t is unsigned */
        bad |= 1;

    /* u"": UTF-16, a surrogate pair above U+FFFF */
    const char16_t s16[] = u"\u00e9\U0001F600";
    if (s16[0] != 0xe9 || s16[1] != 0xd83d || s16[2] != 0xde00 || s16[3] != 0)
        bad |= 2;
    const char16_t a16[] = u"AB";
    if (a16[0] != 0x41 || a16[1] != 0x42 || a16[2] != 0)
        bad |= 2;
    const char16_t *p16 = u"xyz";
    if (p16[0] != 'x' || p16[2] != 'z' || p16[3] != 0)
        bad |= 2;

    /* U"": UTF-32 */
    const char32_t s32[] = U"A\U0001F600";
    if (s32[0] != 0x41 || s32[1] != 0x1F600 || s32[2] != 0)
        bad |= 4;

    /* L"": UTF-32 in a 32-bit wchar_t */
    const wchar_t sw[] = L"A\u00e9";
    if (sw[0] != 0x41 || sw[1] != 0xe9 || sw[2] != 0)
        bad |= 8;

    /* element counts and sizes */
    if (sizeof s16 / sizeof s16[0] != 4 || sizeof s32 / sizeof s32[0] != 3
        || sizeof sw / sizeof sw[0] != 3 || sizeof a16 / sizeof a16[0] != 3)
        bad |= 16;
    if (sizeof u"ab" != 6 || sizeof U"ab" != 12 || sizeof L"ab" != 12)
        bad |= 16;

    /* concatenation with an unprefixed literal takes the wide prefix (6.4.5p5) */
    const char16_t c16[] = u"a" "b" "\u00e9";
    if (sizeof c16 != 8 || c16[0] != 'a' || c16[1] != 'b' || c16[2] != 0xe9 || c16[3] != 0)
        bad |= 32;

    /* static storage */
    if (g16[1] != 0xd83d || g16[2] != 0xde00 || g32[1] != 0x1F600 || g32[2] != 0)
        bad |= 64;

    return bad;
}
