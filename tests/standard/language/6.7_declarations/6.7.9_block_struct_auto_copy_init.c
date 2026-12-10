/* LANG-6.7.9-05b — Block-scope automatic struct copy-init (control row).
 * ISO C17 6.7.9p13: a structure with automatic storage may be initialized by
 * "a single expression of compatible structure type". This verifies that the
 * #238 fix does not reject valid copy-initialization. */

#include <stdio.h>

struct T { int a, b; };

int main(void)
{
    struct T src = { 10, 20 };
    struct T v = src;   /* valid: copy-init from same-type object */
    printf("%d %d\n", v.a, v.b);
    return (v.a == 10 && v.b == 20) ? 0 : 1;
}
