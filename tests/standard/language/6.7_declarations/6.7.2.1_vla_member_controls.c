/* 6.7.2.1_vla_member_controls.c — LANG-6.7.2.1-15 controls (#281).
 * Verify=run, exit 0. Member array bounds that are integer constant
 * expressions stay accepted with their sizes (6.6p6): literals,
 * enumerators, sizeof (of a type and of an expression, including one that
 * names a non-constant object), casts, inner bounds, a flexible array
 * member (6.7.2.1p18), a pointer to a constant-size array and a union, at
 * file scope and at block scope. B2 is only compiled: its bound is
 * `sizeof expr` at block scope, which must not be taken for a VLA bound. */
int n = 4;
int x;
enum { E = 3 };
struct C1 { char m[4]; };
struct C2 { char m[E]; };
struct C3 { char m[sizeof(int)]; };
struct C4 { char m[sizeof x * 2]; };
struct C5 { char m[sizeof n]; };
struct C6 { char m[(short)5]; };
struct C7 { char m[2][E + 1]; };
struct C8 { int k; char m[]; };
struct C9 { char (*p)[E]; };
union  C10 { char m[E * 2]; int i; };
int main(void) {
    int lv = 0;
    struct B1 { char m[E]; };
    struct B2 { char m[sizeof lv * 3]; };
    (void)lv;
    (void)sizeof(struct B2);
    if (sizeof(struct C1) != 4) return 1;
    if (sizeof(struct C2) != 3) return 2;
    if (sizeof(struct C3) != 4) return 3;
    if (sizeof(struct C4) != 8) return 4;
    if (sizeof(struct C5) != 4) return 5;
    if (sizeof(struct C6) != 5) return 6;
    if (sizeof(struct C7) != 8) return 7;
    if (sizeof(struct C8) != 4) return 8;
    if (sizeof(((struct C9 *)0)->p[0]) != 3) return 9;
    if (sizeof(union C10) != 8) return 10;
    if (sizeof(struct B1) != 3) return 11;
    return 0;
}
