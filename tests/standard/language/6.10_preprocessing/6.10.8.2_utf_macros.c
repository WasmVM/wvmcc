/* #179 — u'' / u"" are UTF-16 and U'' / U"" are UTF-32 (#168), so wvmcc must
 * predefine __STDC_UTF_16__ and __STDC_UTF_32__ as the integer constant 1
 * (C17 6.10.8.2), in hosted and freestanding mode alike. Registered twice:
 * compiled -ffreestanding (the _Static_asserts) and built hosted and run (main). */
#ifndef __STDC_UTF_16__
#error "__STDC_UTF_16__ must be predefined"
#endif
#ifndef __STDC_UTF_32__
#error "__STDC_UTF_32__ must be predefined"
#endif
_Static_assert(__STDC_UTF_16__ == 1, "__STDC_UTF_16__ must be 1");
_Static_assert(__STDC_UTF_32__ == 1, "__STDC_UTF_32__ must be 1");
int main(void) { return __STDC_UTF_16__ == 1 && __STDC_UTF_32__ == 1 ? 0 : 1; }
