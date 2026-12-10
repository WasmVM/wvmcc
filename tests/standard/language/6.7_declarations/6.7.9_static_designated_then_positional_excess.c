/* 6.7.9_static_designated_then_positional_excess.c — LANG-6.7.9-11 (#194).
 * Verify=compile-fail. 6.7.9p2: no initializer shall provide a value for an
 * object not contained in the entity being initialized. After `.b = 2`, the
 * value 3 initializes c and 4 has no member left. */
struct T { int a, b, c; };
static struct T v = { .b = 2, 3, 4 };
int main(void) { return v.a; }
