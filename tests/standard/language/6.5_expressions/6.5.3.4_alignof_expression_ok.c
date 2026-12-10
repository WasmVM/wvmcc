/* LANG-6.5.3.4-07 control — _Alignof(type-name) keeps compiling (#258): a
 * typedef-name, a typedef-name that a block-scope typedef re-declares, struct,
 * array and pointer type-names, and _Alignas(_Alignof(type-name)). Must
 * compile with no diagnostic. */
struct S { int m; };
typedef long long T;

_Static_assert(_Alignof(T) == 8, "typedef-name");
_Static_assert(_Alignof(struct S) == 4, "struct");
_Static_assert(_Alignof(int[4]) == 4, "array");
_Static_assert(_Alignof(long long *) == 8, "pointer");
_Static_assert(_Alignof(const volatile int) == 4, "qualified");
struct A { _Alignas(_Alignof(double)) char c; };
_Static_assert(_Alignof(struct A) == 8, "_Alignas(_Alignof(type-name))");
_Alignas(_Alignof(T)) char c8;
unsigned long ok1 = _Alignof(T) + _Alignof(struct S);

unsigned long blk(void) {
    typedef char T;
    unsigned long a = _Alignof(T);
    _Static_assert(_Alignof(T) == 1, "block-scope typedef");
    return a;
}
