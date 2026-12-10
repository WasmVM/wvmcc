/* LANG-6.4.4.1-02 — 6.4.4.1p5: an unsuffixed integer constant has the first
 * type in its list that can represent its value. Decimal: int, long int,
 * long long int; octal and hexadecimal: int, unsigned int, long int,
 * unsigned long int, long long int, unsigned long long int. wvmcc is LP64
 * (docs/spec.md), so long already holds every value long long could, and
 * no unsuffixed constant reaches long long. A suffix starts the list at a
 * later type; the suffixed rows are values outside the first type of their
 * list, with a value that fits the first type as a control. Small suffixed
 * constants are in lexer_integer_test. Verify=static-assert. */
#define TYPE_IS(e, ty) _Static_assert(_Generic((e), ty: 1, default: 0), #e " has type " #ty)

/* decimal */
TYPE_IS(2147483647, int);
TYPE_IS(2147483648, long);
TYPE_IS(4294967296, long);
TYPE_IS(9223372036854775807, long);

/* hexadecimal */
TYPE_IS(0x7fffffff, int);
TYPE_IS(0x80000000, unsigned int);
TYPE_IS(0xffffffff, unsigned int);
TYPE_IS(0x100000000, long);
TYPE_IS(0x7fffffffffffffff, long);
TYPE_IS(0x8000000000000000, unsigned long);
TYPE_IS(0xffffffffffffffff, unsigned long);

/* octal */
TYPE_IS(017777777777, int);
TYPE_IS(020000000000, unsigned int);
TYPE_IS(040000000000, long);
TYPE_IS(01000000000000000000000, unsigned long);

/* u / U: unsigned int, unsigned long int, unsigned long long int */
TYPE_IS(4294967295u, unsigned int);
TYPE_IS(4294967296u, unsigned long);
TYPE_IS(0x100000000u, unsigned long);
TYPE_IS(040000000000u, unsigned long);

/* l / L: decimal long int, long long int; octal/hex long int,
 * unsigned long int, long long int, unsigned long long int */
TYPE_IS(2147483648l, long);
TYPE_IS(0x7fffffffffffffffl, long);
TYPE_IS(0x8000000000000000l, unsigned long);

/* ll / LL: decimal long long int; octal/hex long long int,
 * unsigned long long int */
TYPE_IS(0x7fffffffffffffffll, long long);
TYPE_IS(0x8000000000000000ll, unsigned long long);
TYPE_IS(01000000000000000000000ll, unsigned long long);
