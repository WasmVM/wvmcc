/* LANG-6.7.9-02 (#183) — an initializer must not exceed the entity initialized
 * (6.7.9p2). Brace elision does not change that: the third value has no member
 * of `s` left to initialize. */
struct In { int x, y; };
static struct In s = { 1, 2, 3 };
