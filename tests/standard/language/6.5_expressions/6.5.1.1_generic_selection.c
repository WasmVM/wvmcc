/* LANG-6.5.1.1-01 — a generic selection picks the association whose type is
 * compatible with the type of the controlling expression, else `default`
 * (C17 6.5.1.1p2, p3). Includes a member access through a pointer used in a
 * _Static_assert, which wvmcc once rejected there, and controlling expressions
 * of pointer type (an object, a cast and a member, #277), and qualifiers
 * (#320): the controlling type loses its top-level ones (6.3.2.1p2), an
 * association keeps its own. Verify=static-assert. */
struct s { int m; double d; };
static struct s *ps;
static char *gp;
static int *ip;
static struct t { char *p; } *pt;
static int gi;

_Static_assert(_Generic(ps->m, int: 1, default: 0), "int member");
_Static_assert(_Generic(ps->d, double: 1, default: 0), "double member");
_Static_assert(_Generic(1L, int: 2, long: 1, default: 0) == 1, "long constant");
_Static_assert(_Generic(1.0f, double: 2, float: 1, default: 0) == 1, "float constant");
_Static_assert(_Generic('a', char: 2, int: 1, default: 0) == 1, "a character constant has type int");
_Static_assert(_Generic(0u, int: 1, default: 2) == 2, "no compatible association: default");
_Static_assert(_Generic(gp, char *: 1, default: 0), "char * object");
_Static_assert(_Generic((char *)0, char *: 1, default: 0), "cast to char *");
_Static_assert(_Generic(pt->p, default: 1), "char * member, default only");
_Static_assert(_Generic(gp, int *: 2, char *: 1, default: 0) == 1, "pointer type chosen among pointers");
_Static_assert(_Generic(gp, int *: 1, default: 0) == 0, "no compatible pointer association: default");
_Static_assert(_Generic(pt->p, int *: 2, char *: 1) == 1, "member, no default");
_Static_assert(_Generic(ip, int (*)(int): 2, int *: 1) == 1, "pointer to function is not int *");
_Static_assert(_Generic(ip, int (*)[2]: 2, int *: 1) == 1, "pointer to array is not int *");
_Static_assert(_Generic(gp, char *: 1, default: ps->m), "an unselected association is not evaluated");
_Static_assert(_Generic(&gi, int *: 1, default: 0), "address of an int object");

typedef int *IP;
static const int ci;
static int *const kp;
static const IP kip;
_Static_assert(_Generic(gi, const int: 2, int: 1) == 1, "a const-qualified association does not match int");
_Static_assert(_Generic(gi, int const: 2, default: 1) == 1, "nor does int const");
_Static_assert(_Generic(ci, int: 1, default: 0), "the controlling type loses its qualifiers");
_Static_assert(_Generic(ip, const int *: 2, int *: 1) == 1, "qualifiers below the pointer count");
_Static_assert(_Generic(kp, int *: 1, default: 0), "a const pointer controls as a pointer");
_Static_assert(_Generic(kip, IP: 1, default: 0), "a typedef association, a const typedef'd controlling");

int main(void) { return 0; }
