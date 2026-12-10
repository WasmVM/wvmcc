/* 6.7.2.3_enum_tag_reference.c — LANG-6.7.2.3-06 (#241). Verify=run, exit 0.
 * A later `enum E` that is not followed by an enumerator list refers to the
 * enumerated complete type already declared (6.7.2.3p3, p8): an object, a static
 * object and a prototype are references, not second definitions. Before #241 each
 * of these file-scope uses was rejected with "duplicate enum tag definition". */
enum E { A, B };
enum E e1 = B;                         /* R1: an object of the type (issue repro) */
static enum E e2 = A;                  /* R2: a static object */
enum E f(enum E x);                    /* R3: a prototype — parameter and return */
enum F { C = 5, D };
enum F g = D;                          /* R4: a second enumeration works too */
enum E f(enum E x) { return x; }
int main(void)
{
    if (e1 != B || e2 != A) return 1;
    if (f(B) != B) return 2;
    if (g != 6 || C != 5) return 3;
    return 0;
}
