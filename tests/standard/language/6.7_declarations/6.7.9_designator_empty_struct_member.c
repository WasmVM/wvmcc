/* LANG-6.7.9-11 (#207) — a designated member that is an empty struct (an
 * extension) cannot take a non-braced value. Before #207 wvmcc did not
 * terminate; since #218 the empty struct is itself an error (6.7.2.1p1). */
struct E {};
struct H { struct E e; int z; };
int f(void) { struct H h = { .e = 1, 2 }; return h.z; }
