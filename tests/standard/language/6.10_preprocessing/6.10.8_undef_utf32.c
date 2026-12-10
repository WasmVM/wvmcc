/* #179 — __STDC_UTF_32__ is a predefined macro, so it shall not be the subject
 * of a #undef (C17 6.10.8p2). A conforming compiler must reject this TU. */
#undef __STDC_UTF_32__
int main(void) { return 0; }
