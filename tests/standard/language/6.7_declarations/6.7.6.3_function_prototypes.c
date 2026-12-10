/* LANG-6.7.6.3-01 — function declarators (C17 6.7.6.3p5,p10): a prototype
 * declares the types of the parameters; the special case of an unnamed
 * parameter of type void as the only item in the list specifies that the
 * function has no parameters. */

int nullary(void);          /* prototype: no parameters */
int add(int a, int b);      /* prototype with named parameters */
int scale(int, int);        /* parameter names optional in a declaration */

int nullary(void) { return 7; }

struct Pair { int a, b; };
typedef struct Pair Pair;
typedef struct Pair *Handle;
typedef int Rows[3];
static Pair pair = { 8, 9 };
static Rows rows;
static int handle_calls;
/* Built in a local rather than `return pair;`: copying a file-scope struct
 * straight into the return slot is a separate open defect, not this row's. */
Pair mk_pair(void) { Pair t; t.a = 8; t.b = 9; return t; }
Handle mk_handle(void) { handle_calls++; return &pair; }
Rows *mk_rows(void) { return &rows; }
Handle mk_handle_proto(void);
int add(int a, int b) { return a + b; }
int scale(int v, int k) { return v * k; }

int main(void) {
    if (nullary() != 7) return 1;
    if (add(3, 4) != 7) return 2;
    if (scale(3, 5) != 15) return 3;

    /* Prototype types govern the call: arguments are converted as if by
     * assignment to the parameter types (long -> int here). */
    long big = 5L;
    if (add((int)big, 2) != 7) return 4;

    /* Pointer to function with (void) prototype. */
    int (*fp)(void) = nullary;
    if (fp() != 7) return 5;

    /* `(void)` means no parameters whatever the return type is spelled as.
     * A typedef naming a struct or a pointer takes a different path through
     * the type builder than a builtin does (the parser rewrites builtin
     * typedefs into plain specifiers), and that path used to turn the lone
     * void into a parameter (#142): every call to such a function failed the
     * arity check, and a call through a pointer to it had a signature with an
     * i32 nothing pushed, which failed module validation. */
    Pair p = mk_pair();                        /* struct typedef return     */
    if (p.a != 8 || p.b != 9) return 6;
    if (mk_handle()->a != 8) return 7;         /* pointer typedef return    */
    if (mk_rows() != &rows) return 8;          /* pointer-to-array typedef  */
    if (mk_handle_proto()->b != 9) return 9;   /* prototype first, defined below */
    /* Through a pointer to such a function. The result of a call through a
     * pointer is not typed well enough to read a member through it yet, so
     * the call is observed by its side effect: what this row guards is that
     * the call_indirect signature has no phantom parameter. (The `(*hf)()`
     * spelling is left out: it calls table slot 0 whatever the pointer holds,
     * a separate open defect that `fp` above would expose here.) */
    Handle (*hf)(void) = mk_handle;
    hf();
    if (handle_calls != 2) return 10;          /* mk_handle() above + this one */

    return 0;
}

Handle mk_handle_proto(void) { return &pair; }
