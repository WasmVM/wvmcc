/* LANG-6.4.4.3-01 — 6.4.4.3p2: an enumeration constant has type int, whatever
 * type the enumeration itself is compatible with. Verify=static-assert. */
enum mixed { A, B = -1, C = 0x7fffffff };
enum positive { X = 1, Y = 2 };

_Static_assert(_Generic(A, int: 1, default: 0), "A has type int");
_Static_assert(_Generic(B, int: 1, default: 0), "B has type int");
_Static_assert(_Generic(C, int: 1, default: 0), "C has type int");
_Static_assert(_Generic(X, int: 1, default: 0), "X has type int");
_Static_assert(sizeof(A) == sizeof(int), "sizeof A");
_Static_assert(sizeof(X) == sizeof(int), "sizeof X");
_Static_assert(B == -1 && C == 2147483647, "values");
