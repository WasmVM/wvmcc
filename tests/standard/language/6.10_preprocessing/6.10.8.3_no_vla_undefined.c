/* #299 — wvmcc supports variable length arrays and variably modified types,
 * so it must not define __STDC_NO_VLA__ (C17 6.10.8.3p1), in hosted and
 * freestanding mode alike. Registered twice: compiled -ffreestanding and
 * built hosted and run (main). */
#ifdef __STDC_NO_VLA__
#error "__STDC_NO_VLA__ must not be defined"
#endif
int main(void) { return 0; }
