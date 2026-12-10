/* LANG-6.8.6.4-01 — If a `return` statement with an expression is executed,
 * the value of the expression is returned to the caller, converted to the
 * return type of the function as if by assignment to an object of that type
 * (ISO C17 6.8.6.4p3). */

struct Pair { int a, b; };
struct Big { long x[4]; };
static struct Pair pair = { 8, 9 };
static struct Pair pairs[2] = { { 1, 2 }, { 3, 4 } };
static struct Big big = { { 10, 20, 30, 40 } };
static struct Pair return_file_scope(void) { return pair; }
static struct Pair return_file_scope_element(void) { return pairs[1]; }
static struct Pair return_static_local(void) { static struct Pair s = { 6, 7 }; return s; }
static struct Pair return_through_pointer(struct Pair *pp) { return *pp; }
static struct Pair return_local(void) { struct Pair t = pair; return t; }
static struct Big return_big(void) { return big; }

static int return_double_as_int(void)
{
    return 3.75;            /* converted as by assignment: truncates to 3 */
}

static unsigned char return_wrapped(void)
{
    return 260;             /* converted to unsigned char: 260 % 256 = 4 */
}

static long return_int_as_long(void)
{
    int v = -7;
    return v;               /* int -> long, value preserved */
}

static double return_int_as_double(void)
{
    return 5;               /* int -> double, exact */
}

int main(void)
{
    if (return_double_as_int() != 3) return 1;
    if (return_wrapped() != 4) return 2;
    if (return_int_as_long() != -7L) return 3;
    if (return_int_as_double() != 5.0) return 4;

    /* A structure is returned by value: the caller receives a copy of the
     * object named by the expression, wherever that object lives. The copy
     * into the return slot used to read the shadow stack unconditionally, so
     * returning a file-scope object handed back the stack's bytes at its
     * offset — zeros, with no diagnostic (#145). A local was always right,
     * which is why `return t;` never showed it. */
    struct Pair p = return_file_scope();
    if (p.a != 8 || p.b != 9) return 5;
    p = return_file_scope_element();
    if (p.a != 3 || p.b != 4) return 6;
    p = return_static_local();
    if (p.a != 6 || p.b != 7) return 7;
    p = return_through_pointer(&pairs[0]);         /* pointee at file scope */
    if (p.a != 1 || p.b != 2) return 8;
    struct Pair local = { 11, 12 };
    p = return_through_pointer(&local);            /* pointee on the stack  */
    if (p.a != 11 || p.b != 12) return 9;
    p = return_local();
    if (p.a != 8 || p.b != 9) return 10;
    struct Big b = return_big();                    /* an array member too   */
    if (b.x[0] != 10 || b.x[3] != 40) return 11;

    return 0;
}
