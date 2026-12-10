/* LANG-6.7.9-05 — Block-scope automatic struct initialized with an incompatible
 * expression (ISO C17 6.7.9p13, 6.5.16.1). A structure object with automatic
 * storage duration shall be initialized by a brace-enclosed list or a single
 * expression of compatible structure type; `struct T v = 5;` violates this and
 * must be rejected at the declarator (at the declarator, as host cc reports), not left to Wasm validation. */

struct T { int a, b; };

int main(void)
{
    struct T v = 5;   /* ill-formed: initializing 'struct T' with incompatible type 'int' */
    return v.a;
}
