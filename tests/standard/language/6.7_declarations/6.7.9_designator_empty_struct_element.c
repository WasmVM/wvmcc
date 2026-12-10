/* LANG-6.7.9-11 (#207) — an array element that is an empty struct (an
 * extension) cannot take a non-braced value. Before #207 wvmcc did not
 * terminate; since #218 the empty struct is itself an error (6.7.2.1p1). */
struct E {};
int f(void) { struct E v[2] = { [0] = 1 }; (void)v; return 0; }
