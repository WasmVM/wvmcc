/* LANG-6.4.4.4-03 — 6.4.4.4p10, J.3.4: the value of an integer character
 * constant holding more than one character, or a character that is not a
 * single byte, is implementation-defined. wvmcc packs the bytes, first byte
 * most significant, keeps the last four and reads them as int (docs/spec.md).
 * #292: wvmcc used only the last byte ('ab' was 98), and #if rejected such a
 * constant. The same value must come out of a _Static_assert, an enumerator,
 * a static object, an automatic object and #if (6.10.1p4). Single-character
 * constants keep their values; in #if, a single escape sequence once gave an
 * error and must give the value it has in an expression ('a' is a control).
 * 'é' is U+00E9, UTF-8 C3 A9.
 * Verify=exit: 0 on success, otherwise the failing row's number. */
#define AB    24930        /* 0x6162 */
#define ABCDE 0x62636465
#define AFF   25087        /* 0x61ff */
#define EACUTE 0xC3A9

_Static_assert('ab' == AB, "'ab'");
_Static_assert('abcde' == ABCDE, "'abcde'");
_Static_assert('a\xff' == AFF, "'a\\xff'");
_Static_assert('é' == EACUTE, "'é'");
_Static_assert('a' == 97 && '\xff' == -1, "single characters");

#if 'ab' != AB || 'abcde' != ABCDE || 'a\xff' != AFF || 'é' != EACUTE
#error "#if value differs"
#endif

/* #if: single characters, each compared against its value */
#if '\n' != 10
#error "#if '\n'"
#endif
#if '\0' != 0
#error "#if '\0'"
#endif
#if '\x41' != 65
#error "#if '\x41'"
#endif
#if '\xff' != -1
#error "#if '\xff'"
#endif
#if '\'' != 39
#error "#if '\''"
#endif
#if 'a' != 97
#error "#if 'a'"
#endif
#if '\n' == 10 && '\0' == 0 && '\x41' == 65 && '\xff' == -1 && '\'' == 39 && 'a' == 97
#define IF_SINGLE 1
#endif
_Static_assert(IF_SINGLE == 1, "#if single characters");

enum { E_AB = 'ab', E_ABCDE = 'abcde', E_AFF = 'a\xff', E_EACUTE = 'é', E_A = 'a', E_FF = '\xff' };

static int s_ab = 'ab', s_abcde = 'abcde', s_aff = 'a\xff', s_eacute = 'é', s_a = 'a', s_ff = '\xff';

int main(void) {
    int a_ab = 'ab', a_abcde = 'abcde', a_aff = 'a\xff', a_eacute = 'é', a_a = 'a', a_ff = '\xff';

    if (E_AB != AB || E_ABCDE != ABCDE || E_AFF != AFF || E_EACUTE != EACUTE) return 1;
    if (s_ab != AB || s_abcde != ABCDE || s_aff != AFF || s_eacute != EACUTE) return 2;
    if (a_ab != AB || a_abcde != ABCDE || a_aff != AFF || a_eacute != EACUTE) return 3;
    if (E_A != 97 || s_a != 97 || a_a != 97) return 4;
    if (E_FF != -1 || s_ff != -1 || a_ff != -1) return 5;
    return 0;
}
