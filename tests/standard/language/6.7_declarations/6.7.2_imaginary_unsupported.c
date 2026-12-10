/* LANG-6.7.2-05 (#175) — _Imaginary is not a type specifier in the 6.7.2p1
 * syntax; only annex G (G.2) makes it one, and wvmcc does not define
 * __STDC_IEC_559_COMPLEX__ (it defines __STDC_NO_COMPLEX__, 6.10.8.3p2). Each
 * row is rejected at its _Imaginary keyword. One row per -DROW=n. */
#if ROW == 1
double _Imaginary im1;
#elif ROW == 2
_Imaginary float im2;
#endif
