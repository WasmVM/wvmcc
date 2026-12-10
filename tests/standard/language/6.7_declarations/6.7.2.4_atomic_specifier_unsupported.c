/* LANG-6.7.2.4-02 (#175) — 6.7.2.4p2 (constraint): atomic type specifiers
 * shall not be used if the implementation does not support atomic types.
 * wvmcc defines __STDC_NO_ATOMICS__ (6.10.8.3), so each row is rejected at its
 * _Atomic keyword. Host cc supports atomic types and accepts every row, so the
 * location is the keyword's, not host cc's. One row per -DROW=n. */
#if ROW == 1
_Atomic(int) ai1;
#elif ROW == 2
unsigned long s = sizeof(_Atomic(int));
#endif
