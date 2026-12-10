/* #179 — __STDC_UTF_16__ is a predefined macro, so it shall not be the subject
 * of a #define (C17 6.10.8p2). A conforming compiler must reject this TU. */
#define __STDC_UTF_16__ 2
int main(void) { return __STDC_UTF_16__; }
