/* LANG-6.7.2-03 (#175) — 6.7.2p3 (constraint): the type specifier _Complex
 * shall not be used if the implementation does not support complex types.
 * wvmcc defines __STDC_NO_COMPLEX__ (6.10.8.3), so each row is rejected at its
 * _Complex keyword. Host cc supports complex types and accepts every row, so
 * the location is the keyword's, not host cc's. One row per -DROW=n. */
#if ROW == 1
double _Complex z1;
#elif ROW == 2
float _Complex z2;
#elif ROW == 3
_Complex double z3;
#elif ROW == 4
_Complex z4;
#elif ROW == 5
int f(void) { float _Complex w; (void)w; return 0; }
#elif ROW == 6
unsigned long s = sizeof(double _Complex);
#endif
