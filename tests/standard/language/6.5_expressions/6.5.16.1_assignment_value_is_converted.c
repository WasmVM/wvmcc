/* LANG-6.5.16.1-06 — The value of a simple assignment is the value *after*
 * conversion to the type of the left operand, "not an lvalue" and not the
 * right operand as written (ISO C17 6.5.16.1p2, 6.5.16p3). For a narrow
 * integer object that means the truncated value; for a `_Bool` object, 0 or 1
 * (6.3.1.2).
 *
 * Found while fixing #121, in the same four branches. Only the register-local
 * path applied all of the conversion, the `_Bool` normalization and the width
 * truncation; the three paths for objects that live in memory each applied a
 * subset. Memory itself stayed correct for char/short — the narrow store
 * instruction truncates on its own — so `g = 0x1234; use(g);` read back 0x34
 * while `use(g = 0x1234)` saw 0x1234. `_Bool` was wrong in memory too:
 * `i32.store8` of 42 stores 42, so both the object and the expression value
 * held 42 rather than 1.
 *
 * Every lvalue shape is exercised because each takes a different branch:
 * a plain local (`local.tee`), an address-taken local (shadow-stack slot in
 * mem[1]), a file-scope object (mem[0]), and a member / element / pointer
 * dereference (the general computed-address path). */

static unsigned char g_uc;
static signed char g_sc;
static short g_sh;
static _Bool g_b;

struct S { unsigned char c; _Bool b; };
static struct S g_s;
static unsigned char g_arr[2];

int main(void)
{
    /* --- Plain (register) local. --- */
    {
        unsigned char c;
        if ((c = 0x1234) != 0x34) return 1;
        _Bool b;
        if ((b = 42) != 1) return 2;
    }

    /* --- Address-taken local: lives in the shadow stack. --- */
    {
        unsigned char c;
        unsigned char *pc = &c;
        if ((c = 0x1234) != 0x34) return 3;
        if (*pc != 0x34) return 4;

        _Bool b;
        _Bool *pb = &b;
        if ((b = 42) != 1) return 5;
        if (*pb != 1) return 6;
    }

    /* --- File-scope objects. --- */
    if ((g_uc = 0x1234) != 0x34) return 7;
    if (g_uc != 0x34) return 8;
    if ((g_sc = 0x1F0) != (signed char)0x1F0) return 9;
    if ((g_sh = 0x12345) != (short)0x12345) return 10;
    if ((g_b = 42) != 1) return 11;
    if (g_b != 1) return 12;

    /* --- Member, array element, pointer dereference. --- */
    if ((g_s.c = 0x1234) != 0x34) return 13;
    if ((g_s.b = 42) != 1) return 14;
    if (g_s.b != 1) return 15;
    if ((g_arr[0] = 0x1234) != 0x34) return 16;
    {
        unsigned char c = 0;
        unsigned char *p = &c;
        if ((*p = 0x1234) != 0x34) return 17;
        if (c != 0x34) return 18;
    }

    /* The converted value is what a chained assignment propagates. */
    {
        unsigned char c = 0;
        int i;
        i = (c = 0x1234);
        if (i != 0x34) return 19;
    }

    return 0;
}
