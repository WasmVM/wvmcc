// #317: constraint diagnostics are issued by Semantic, before the AST passes,
// so code a pass removes is diagnosed as written.
//
// Every error row puts its construct in an unused static function, which the
// unused-static-function pass (#314) removes before codegen. The row must
// report its error the same number of times with and without -O0, and no
// other error. The control rows are valid code in a function with external
// linkage (so codegen compiles it) and must compile in both modes.
//
// Drives the real wvmcc binary.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifndef WVMCC_EXE
#error "WVMCC_EXE must be defined"
#endif

struct Result { int rc; std::string out; };

// Run `cmd`, capturing stdout and stderr together.
static Result run(const std::string& cmd) {
    Result r{127, {}};
    std::FILE* p = ::popen((cmd + " 2>&1").c_str(), "r");
    if (!p) return r;
    char buf[512];
    while (std::size_t n = std::fread(buf, 1, sizeof buf, p)) r.out.append(buf, n);
    int st = ::pclose(p);
    r.rc = (st == -1) ? 127 : (st >> 8);
    return r;
}

static int count(const std::string& hay, const std::string& needle) {
    int n = 0;
    for (std::size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + 1)) ++n;
    return n;
}

struct ErrorRow {
    const char* name;
    std::string body;        // the function body, on line 3 of the source
    std::string message;     // the expected error message
    int times;               // how many times it is reported
    std::string at;          // when set: the text the error's column points at
    std::string prefix = ""; // file-scope declarations, on line 1
    std::string head = "";   // the function's declarator; empty: an unused static function
    std::string mode = "-c"; // how wvmcc is run
};

// Line 3 of every source holds the body; line 1 holds file-scope declarations.
static std::string source(const std::string& head, const std::string& body,
                          const std::string& prefix = "") {
    return "enum E { EA = 1 }; " + prefix + "\n"
           + head + " {\n"
           + body + "\n"
           "}\n"
           "int main(void) { return 0; }\n";
}

static const char* kParams = "(int n, int x, long l, double d, int *p, unsigned char u, enum E e)";

int main() {
    const std::string exe = WVMCC_EXE;
    const std::string src = "diag_before_passes.c";
    const std::string out = "diag_before_passes.o";
    const std::string op = "operands of '";
    const std::string intType = "' must have integer type";

    const std::vector<ErrorRow> errors = {
        {"vla-goto", "goto L; goto L; { int a[n]; L: ; }",
         "jump into scope of identifier with variably modified type", 2, ""},
        {"vla-switch", "switch (x) { int a[n]; case 1: ; }",
         "switch jumps into scope of identifier with variably modified type", 1, ""},
        {"case-not-ice", "switch (x) { case x: ; }",
         "case label requires an integer constant expression", 1, "x: ; }"},
        {"case-dup", "switch (x) { case 1: ; case 1: ; }",
         "duplicate case value 1 in switch", 1, ""},
        {"case-dup-converted", "switch (x) { case 1: ; case 0x100000001: ; }",
         "duplicate case value 1 in switch", 1, ""},
        {"case-dup-nested", "switch (x) { { case 1: ; } { case 1: ; } }",
         "duplicate case value 1 in switch", 1, ""},
        {"default-dup", "switch (x) { default: ; default: ; }",
         "more than one 'default' label in a switch", 1, "default: ; }"},
        {"generic-no-match", "(void)_Generic(x, double: 1);",
         "no _Generic association matches the controlling type", 1, ""},
        {"rem-float-lhs",  "(void)(d % 2);",  op + "%" + intType, 1, ""},
        {"rem-float-rhs",  "(void)(2 % d);",  op + "%" + intType, 1, ""},
        {"rem-pointer",    "(void)(p % 2);",  op + "%" + intType, 1, ""},
        // A controlling expression's type is computed twice; reported once.
        {"rem-in-if",      "if (d % 2) ;",    op + "%" + intType, 1, ""},
        {"shl-float",      "(void)(d << 1);", op + "<<" + intType, 1, ""},
        {"shr-float-rhs",  "(void)(1 >> d);", op + ">>" + intType, 1, ""},
        {"shl-pointer",    "(void)(p << 1);", op + "<<" + intType, 1, ""},
        {"and-float",      "(void)(d & 1);",  op + "&" + intType, 1, ""},
        {"or-float",       "(void)(d | 1);",  op + "|" + intType, 1, ""},
        {"xor-float",      "(void)(d ^ 1);",  op + "^" + intType, 1, ""},
        {"and-pointer",    "(void)(p & 1);",  op + "&" + intType, 1, ""},
        {"rem-assign",     "d %= 2;",         op + "%=" + intType, 1, ""},
        {"shl-assign",     "d <<= 1;",        op + "<<=" + intType, 1, ""},
        {"shr-assign-rhs", "x >>= d;",        op + ">>=" + intType, 1, ""},
        {"and-assign",     "d &= 1;",         op + "&=" + intType, 1, ""},
        {"or-assign",      "d |= 1;",         op + "|=" + intType, 1, ""},
        {"xor-assign",     "d ^= 1;",         op + "^=" + intType, 1, ""},
        // Group B: not C constraints, but rejected all the same.
        {"va-start-nonvariadic", "__builtin_va_list ap; __builtin_va_start(ap, 0);",
         "__builtin_va_start used outside a variadic function", 1, ""},
        {"va-list-element", "__builtin_va_list a[1]; __builtin_va_start(a[0], n);",
         "va_list argument must be a plain local variable", 1, "", "", "static void f(int n, ...)"},
        {"va-list-static", "static __builtin_va_list ap; __builtin_va_start(ap, n);",
         "va_list argument must be a plain local variable", 1, "", "", "static void f(int n, ...)"},
        {"va-list-address-taken", "__builtin_va_list ap; __builtin_va_list *pp = &ap; (void)pp; __builtin_va_start(ap, n);",
         "va_list argument must be a plain local variable", 1, "", "", "static void f(int n, ...)"},
        {"va-copy-global", "__builtin_va_list ap; __builtin_va_start(ap, n); __builtin_va_copy(gap, ap);",
         "va_list argument must be a plain local variable", 1, "", "__builtin_va_list gap;", "static void f(int n, ...)"},
        {"setjmp-arity", "if (__builtin_setjmp()) ;", "setjmp expects one argument", 1, ""},
        {"setjmp-context", "long e[2]; int r = __builtin_setjmp(e); (void)r;",
         "setjmp cannot be used here: C17 7.13.1.1p4", 1, ""},
        {"setjmp-freestanding", "long e[2]; if (__builtin_setjmp(e)) ;",
         "setjmp needs the hosted runtime; it is not available with -ffreestanding", 1, "", "", "",
         "-ffreestanding"},
        {"memory-arity", "(void)__builtin_wvmcc_memory_size();",
         "__builtin_wvmcc_memory_size expects (memory index)", 1, ""},
        {"memory-index-not-ice", "(void)__builtin_wvmcc_memory_size(n);",
         "the memory index of __builtin_wvmcc_memory_size must be an integer constant expression", 1, ""},
        {"memory-index-range", "(void)__builtin_wvmcc_memory_grow(15, 1);",
         "__builtin_wvmcc_memory_grow: memory index 15 is out of range (0..14)", 1, ""},
        {"memory-grow-stack", "(void)__builtin_wvmcc_memory_grow(1, 1);",
         "__builtin_wvmcc_memory_grow: mem[1] is the shadow stack, which cannot be grown", 1, ""},
        {"empty-aggregate-init", "struct W w = { 1 }; (void)w;",
         "initializer for aggregate with no elements requires explicit braces", 1, "",
         "struct EE { int : 0; }; struct W { struct EE e; int x; };"},
        {"variadic-struct-arg", "struct S s = {1}; v(1, s);",
         "variadic struct-by-value arguments not yet supported", 1, "",
         "struct S { int a; }; void v(int, ...);"},
        // #323: wvmcc's own extensions.
        {"memidx-block-static", "static int s __attribute__((wvmcc_memidx(3))); (void)s;",
         "wvmcc_memidx is allowed only on a file-scope declaration", 1, ""},
        {"memidx-block-auto", "int a __attribute__((wvmcc_memidx(2))) = 1; (void)a;",
         "wvmcc_memidx is allowed only on a file-scope declaration", 1, ""},
        {"memidx-range", ";",
         "wvmcc_memidx index must be in 2..14 (0/1 reserved, 15 is the function-pointer tag)", 2, "",
         "int g1 __attribute__((wvmcc_memidx(1))); int g15 __attribute__((wvmcc_memidx(15)));"},
        {"memidx-no-index", ";", "wvmcc_memidx requires an integer memory index", 1, "",
         "int g0 __attribute__((wvmcc_memidx));"},
        {"longjmp-arity", "__builtin_wvmcc_longjmp(0);",
         "__builtin_wvmcc_longjmp expects (jmp_buf, int)", 1, ""},
        // A TU that throws the longjmp tag cannot also call setjmp, whichever comes first.
        {"longjmp-tag-setjmp-first", "__builtin_wvmcc_longjmp(jb, 1);",
         "a translation unit cannot both define the longjmp tag and call setjmp", 1, "",
         "long jb[2]; int sj(void) { if (__builtin_setjmp(jb)) return 1; return 0; }"},
        {"longjmp-tag-longjmp-first", "if (__builtin_setjmp(jb)) ;",
         "a translation unit cannot both define the longjmp tag and call setjmp", 1, "",
         "long jb[2]; void lj(void) { __builtin_wvmcc_longjmp(jb, 1); }"},
        // #320 group B: constraint violations the Wasm validator used to catch.
        {"ptr-plus-float", "(void)(p + 1.0);", "invalid operands to binary '+'", 1, "+ 1.0);"},
        {"float-plus-ptr", "(void)(1.0 + p);", "invalid operands to binary '+'", 1, "+ p);"},
        {"ptr-add-assign-float", "p += 1.0;", "operand of '+=' must have integer type", 1, "1.0;"},
        {"ternary-struct-int", "struct S s = {1}; (void)(x ? s : 1);",
         "second and third operands of '?:' have incompatible types", 1, "", "struct S { int a; };"},
        {"ternary-int-struct", "struct S s = {1}; (void)(x ? 1 : s);",
         "second and third operands of '?:' have incompatible types", 1, "", "struct S { int a; };"},
        {"address-of-rvalue", "(void)&(x + 1);", "cannot take the address of an rvalue", 1, "&(x + 1);"},
        {"subscript-float", "int a[2]; (void)a[1.0];", "array subscript is not an integer", 1, "[1.0];"},
        {"subscript-float-base", "(void)(1.0[p]);", "array subscript is not an integer", 1, "[p]);"},
        {"struct-assign-int", "struct S s; s = 1;",
         "assigning a scalar value to a struct/union object", 1, "= 1;", "struct S { int a; };"},
        {"switch-float", "switch (d) { case 1: ; }",
         "controlling expression of 'switch' must have integer type", 1, "d) {"},
        {"init-void", "int y = g(); (void)y;",
         "initializing a scalar with an expression of void type", 1, "y = g();", "void g(void);"},
        {"array-size-float", "int a[1.0]; (void)a;",
         "size of array has non-integer type (C17 6.7.6.2p1)", 1, "1.0]"},
        {"vla-size-float", "int a[d]; (void)a;",
         "size of array has non-integer type (C17 6.7.6.2p1)", 1, "d]"},
        {"cast-void", "(void)(int)g();", "operand of cast must have scalar type", 1, "g();", "void g(void);"},
        // #320 group A, 6.5.5p2 / 6.5.6p3 / 6.5.8p2 / 6.5.9p2.
        {"mul-pointer", "(void)(p * 2);", "operands of '*' must have arithmetic type", 1, "* 2);"},
        {"div-pointer", "(void)(p / 2);", "operands of '/' must have arithmetic type", 1, "/ 2);"},
        {"mul-struct", "struct S s = {1}; (void)(s * 2);", "operands of '*' must have arithmetic type", 1,
         "* 2);", "struct S { int a; };"},
        {"lt-pointer-float", "(void)(p < 1.0);", "invalid operands to binary '<'", 1, "< 1.0);"},
        {"lt-struct", "struct S s = {1}; (void)(s < s);", "invalid operands to binary '<'", 1, "< s);",
         "struct S { int a; };"},
        {"lt-pointer-int", "(void)(p < 1);", "invalid operands to binary '<'", 1, "< 1);"},
        {"eq-pointer-int", "(void)(p == 5);", "invalid operands to binary '=='", 1, "== 5);"},
        {"eq-pointer-float", "(void)(p == 1.0);", "invalid operands to binary '=='", 1, "== 1.0);"},
        {"eq-struct", "struct S s = {1}; (void)(s == s);", "invalid operands to binary '=='", 1, "== s);",
         "struct S { int a; };"},
        {"sub-int-pointer", "(void)(1 - p);", "invalid operands to binary '-'", 1, "- p);"},
        // #320 group A, 6.5.6p2 / 6.5.2.4p1 / 6.5.3.4p1 / 6.5.2.3p2: incomplete types.
        {"void-ptr-add", "void *v = p; (void)(v + 1);",
         "arithmetic on a pointer to an incomplete type", 1, "v + 1);"},
        {"void-ptr-inc", "void *v = p; v++;", "arithmetic on a pointer to an incomplete type", 1, "v++;"},
        {"fn-designator-add", "(void)(g + 1);", "arithmetic on a pointer to a function type", 1,
         "g + 1);", "void g(void);"},
        {"incomplete-ptr-inc", "struct U *q = 0; q++;",
         "arithmetic on a pointer to an incomplete type", 1, "q++;", "struct U;"},
        {"sizeof-incomplete", "(void)sizeof(struct U);",
         "invalid application of 'sizeof' to an incomplete type 'struct U'", 1, "sizeof(struct U);",
         "struct U;"},
        {"sizeof-incomplete-expr", "struct U *q = 0; (void)sizeof(*q);",
         "invalid application of 'sizeof' to an incomplete type 'struct U'", 1, "*q);", "struct U;"},
        {"member-incomplete", "struct U *q = 0; (void)q->a;",
         "member access into incomplete type 'struct U'", 1, "", "struct U;"},
        // #320 group A, 6.5.16.1p1 / 6.5.16.2p2 / 6.7.9p11 / 6.5.2.2p2 / 6.8.6.4p3.
        {"compound-struct-add", "struct S s; s += 1;",
         "operand of '+=' must have arithmetic or pointer type", 1, "s += 1;", "struct S { int a; };"},
        {"init-int-from-ptr", "int y = p; (void)y;",
         "initialization makes integer from pointer without a cast", 1, "y = p;"},
        {"assign-int-from-ptr", "x = p;", "assignment makes integer from pointer without a cast", 1, "= p;"},
        {"init-ptr-from-int", "int *q = 5; (void)q;",
         "initialization makes pointer from integer without a cast", 1, "q = 5;"},
        {"assign-ptr-from-int", "p = 5;", "assignment makes pointer from integer without a cast", 1, "= 5;"},
        {"arg-ptr-from-int", "h(5);", "passing argument 1 of 'h' makes pointer from integer without a cast", 1,
         "5);", "void h(int *);"},
        {"init-incompatible-ptr", "int *q = &d; (void)q;",
         "initialization from incompatible pointer type", 1, "q = &d;"},
        {"assign-struct-mismatch", "struct S s; struct T t = {1}; s = t;",
         "assignment from incompatible type", 1, "= t;", "struct S { int a; }; struct T { int a; };"},
        {"init-fnptr-mismatch", "double (*fp)(double) = g2; (void)fp;",
         "initialization from incompatible pointer type", 1, "fp)(double) =", "int g2(int);"},
        {"init-objptr-from-fn", "int *q = g2; (void)q;",
         "initialization from incompatible pointer type", 1, "q = g2;", "int g2(int);"},
        {"init-fnptr-from-voidptr", "void *v = p; int (*fp)(int) = (void *)v; (void)fp;",
         "initialization from incompatible pointer type", 1, "fp)(int) ="},
        {"return-struct-as-int", "return s;", "return from incompatible type", 1, "s;",
         "struct S { int a; };", "static int r(struct S s)"},
        {"return-ptr-as-int", "return q;", "return makes integer from pointer without a cast", 1, "q;",
         "", "static int r(int *q)"},
        {"return-int-as-ptr", "return y;", "return makes pointer from integer without a cast", 1, "y;",
         "", "static int *r(int y)"},
        // #320 A20: a pointer conversion that drops a qualifier of the pointee.
        {"assign-discards-const", "const int c = 1; int *q; q = &c; (void)q;",
         "assignment discards 'const' qualifier from pointer target type", 1, "= &c;"},
        {"init-discards-volatile", "volatile int c = 1; int *q = &c; (void)q;",
         "initialization discards 'volatile' qualifier from pointer target type", 1, "q = &c;"},
        {"init-discards-const-typedef", "typedef const int CI; CI c = 1; void *v = &c; (void)v;",
         "initialization discards 'const' qualifier from pointer target type", 1, "v = &c;"},
        {"arg-discards-const", "const int c = 1; h(&c);",
         "passing argument 1 of 'h' discards 'const' qualifier from pointer target type", 1,
         "&c);", "void h(int *);"},
        {"return-discards-const", "return q;", "return discards 'const' qualifier from pointer target type", 1,
         "q;", "", "static char *r(const char *q)"},
        // #320 A14, A22, A24-A26.
        {"ternary-ptr-float", "(void)(x ? p : 1.0);",
         "second and third operands of '?:' have incompatible types", 1, "x ? p"},
        {"cast-to-struct", "(void)(struct S)x;", "conversion to non-scalar type requested", 1, "(struct S)x;",
         "struct S { int a; };"},
        {"cast-to-array", "(void)(int[2])x;", "conversion to non-scalar type requested", 1, "(int[2])x;"},
        {"sizeof-bitfield", "struct B s = {1}; (void)sizeof(s.b);",
         "invalid application of 'sizeof' to a bit-field", 1, "s.b);", "struct B { int b : 3; };"},
        {"generic-duplicate", "(void)_Generic(x, int: 1, char: 3, int: 2);",
         "'_Generic' specifies two compatible types", 1, "int: 2"},
        {"switch-pointer", "switch (p) { default: ; }",
         "controlling expression of 'switch' must have integer type", 1, "p) {"},
        // #320 A7-A9: a pointer compared with an integer that reads an object
        // is never a null pointer constant (6.5.9p2).
        {"eq-pointer-var", "(void)(p == x);", "invalid operands to binary '=='", 1, "== x);"},
        {"ne-var-pointer", "(void)(x != p);", "invalid operands to binary '!='", 1, "!= p);"},
        {"eq-pointer-call", "(void)(p == h());", "invalid operands to binary '=='", 1, "== h());",
         "int h(void);"},
        // #320 A11/A12: ++, --, +=, -= and '-' on a pointer to an incomplete
        // or a function type (6.5.3.1p1, 6.5.16.2p1, 6.5.6p3).
        {"void-ptr-preinc", "void *v = p; ++v;", "arithmetic on a pointer to an incomplete type", 1, "v;"},
        {"incomplete-ptr-predec", "struct U *q = 0; --q;", "arithmetic on a pointer to an incomplete type", 1,
         "q;", "struct U;"},
        {"fnptr-preinc", "void (*fp)(void) = 0; ++fp;", "arithmetic on a pointer to a function type", 1, "fp;"},
        {"void-ptr-add-assign", "void *v = p; v += 1;", "arithmetic on a pointer to an incomplete type", 1,
         "v += 1;"},
        {"fnptr-sub-assign", "void (*fp)(void) = 0; fp -= 1;", "arithmetic on a pointer to a function type", 1,
         "fp -= 1;"},
        {"void-ptr-diff", "void *v = p; (void)(v - v);", "arithmetic on a pointer to an incomplete type", 1,
         "v - v);"},
        {"fn-designator-sub", "(void)(g - 1);", "arithmetic on a pointer to a function type", 1, "g - 1);",
         "void g(void);"},
        // #320 A16-A21: initializers of objects with static storage duration.
        {"static-init-ptr-from-int", "static int *q = 5; (void)q;",
         "initialization makes pointer from integer without a cast", 1, "q = 5;"},
        {"static-init-discards-const", "static const int c = 1; static int *q = &c; (void)q;",
         "initialization discards 'const' qualifier from pointer target type", 1, "q = &c;"},
        {"file-init-ptr-from-int", ";", "initialization makes pointer from integer without a cast", 1, "",
         "int *fq = 5;"},
        {"file-init-incompatible-ptr", ";", "initialization from incompatible pointer type", 1, "",
         "double fd; int *fq = &fd;"},
        {"file-init-objptr-from-fn", ";", "initialization from incompatible pointer type", 1, "",
         "int g2(int); int *fq = g2;"},
        {"file-init-discards-const", ";", "initialization discards 'const' qualifier from pointer target type", 1,
         "", "const int fc = 1; int *fq = &fc;"},
        // #320 A20: qualifiers below the first pointer level, and those of a cast.
        {"init-deep-add-const", "int **pp = 0; const int **q = pp; (void)q;",
         "initialization from incompatible pointer type", 1, "q = pp;"},
        {"assign-deep-drop-const", "const int **cp = 0; int **q; q = cp; (void)q;",
         "assignment from incompatible pointer type", 1, "= cp;"},
        {"init-discards-const-ptr-layer", "int *const *kp = 0; int **q = kp; (void)q;",
         "initialization discards 'const' qualifier from pointer target type", 1, "q = kp;"},
        {"init-discards-const-ptr-typedef", "typedef int *IP; const IP *kp = 0; IP *q = kp; (void)q;",
         "initialization discards 'const' qualifier from pointer target type", 1, "q = kp;"},
        {"init-discards-const-cast", "int *q = (const int *)p; (void)q;",
         "initialization discards 'const' qualifier from pointer target type", 1, "q = (const"},
        {"assign-discards-const-cast", "int *q; q = (const int *)p; (void)q;",
         "assignment discards 'const' qualifier from pointer target type", 1, "= (const"},
        // #320 A17: an enumeration constant is a null pointer constant only
        // with the value 0 (EA is 1).
        {"init-ptr-from-enum", "int *q = EA; (void)q;",
         "initialization makes pointer from integer without a cast", 1, "q = EA;"},
        {"eq-pointer-enum", "(void)(p == EA);", "invalid operands to binary '=='", 1, "== EA);"},
        // #320: a pointer to a function does not convert to void *.
        {"init-voidptr-from-fn", "void *v = g2; (void)v;", "initialization from incompatible pointer type", 1,
         "v = g2;", "int g2(int);"},
        {"assign-voidptr-from-fnptr", "void *v; int (*fp)(int) = 0; v = fp; (void)v;",
         "assignment from incompatible pointer type", 1, "= fp;"},
        // #320: an array member has its array type.
        {"init-int-from-array-member", "struct M { char buf[8]; } s = {{0}}; int y = s.buf; (void)y;",
         "initialization makes integer from pointer without a cast", 1, "y = s.buf;"},
        {"member-missing-beside-array", "struct M { char buf[8]; } s = {{0}}; (void)s.zz;",
         "no member named 'zz' in object", 1, ""},
        // #320: a pointer to an array whose element loses a qualifier (6.7.3p9).
        {"init-array-ptr-drops-const", "const int (*c)[2] = 0; int (*q)[2] = c; (void)q;",
         "initialization from incompatible pointer type", 1, "q)[2] = c;"},
        {"assign-array-ptr-drops-volatile", "volatile int (*c)[2] = 0; int (*q)[2]; q = c; (void)q;",
         "assignment from incompatible pointer type", 1, "= c;"},
        {"arg-array-ptr-drops-const-2d", "const int (*c)[2][3] = 0; h2(c);",
         "passing argument 1 of 'h2' from incompatible pointer type", 1, "c);", "void h2(int (*)[2][3]);"},
        {"init-array-ptr-drops-const-typedef", "typedef int A2[2]; const A2 *c = 0; A2 *q = c; (void)q;",
         "initialization from incompatible pointer type", 1, "q = c;"},
        {"init-array-ptr-drops-const-cast", "int (*q)[2] = (const int (*)[2])0; (void)q;",
         "initialization from incompatible pointer type", 1, "q)[2] ="},
        // #327: a stray token after a declarator is a syntax error, reported once.
        {"stray-file-scope", ";", "expected ';' after declaration", 1, "", "int sx junk1 junk2 = 5;"},
        {"stray-block-init", "int v junk1 junk2 = 5; (void)v;", "expected ';' after declaration", 1,
         "junk1 junk2 = 5;"},
        {"stray-block-no-init", "int v junk1 junk2; v = 3; (void)v;", "expected ';' after declaration", 1,
         "junk1 junk2;"},
        // #327: GNU forms the parser does not accept in these positions.
        {"stray-attr-second-declarator", "int a, b __attribute__((unused)) = 1; (void)a;",
         "expected ';' after declaration", 1, "__attribute__((unused)) = 1;"},
        {"stray-attr-for-clause", "for (int i __attribute__((unused)) = 0; i < 1; i++) ;",
         "expected ';' after declaration", 1, "__attribute__((unused)) = 0;"},
        {"stray-asm-label", ";", "expected ';' after declaration", 1, "", "int al(void) __asm__(\"g\");"},
        // #328: a member whose type is completed only later in the TU.
        {"member-completed-later", ";", "field 'u' has incomplete type 'struct U'", 1, "",
         "struct U; struct B { struct U u; }; struct U { int x; };"},
        {"member-completed-later-typedef-array", ";", "field 'u' has incomplete type 'struct U'", 1, "",
         "struct U; typedef struct U UT; struct B { UT u[2]; }; struct U { int x; };"},
        {"member-completed-later-block", "struct U; struct B { struct U u; }; struct U { int x; };",
         "field 'u' has incomplete type 'struct U'", 1, "u; }; struct U {"},
        // #330: `static` and type qualifiers in an array declarator.
        {"array-static-not-outermost", ";",
         "'static' in an array declarator is only allowed in the outermost array type derivation of a function parameter",
         1, "", "void g3(int a[2][static 3]);"},
        {"array-qual-under-pointer", ";",
         "type qualifiers in an array declarator are only allowed in the outermost array type derivation of a function parameter",
         1, "", "void g4(int (*p)[const 3]);"},
        {"array-qual-file-scope", ";", "type qualifiers in an array declarator are only allowed in a function parameter",
         1, "", "int qa[const 2];"},
        {"array-qual-block", "int qa[const 2]; (void)qa;",
         "type qualifiers in an array declarator are only allowed in a function parameter", 1, "qa[const"},
        {"array-static-member", ";", "'static' in an array declarator is only allowed in a function parameter",
         1, "", "struct SM { int a[static 2]; };"},
        {"array-qual-member-block", "struct SQ { int a[const 2]; } sq; (void)sq;",
         "type qualifiers in an array declarator are only allowed in a function parameter", 1, "a[const"},
        // #331: a string literal nested in a brace-enclosed initializer.
        {"nested-string-too-long", ";", "initializer-string for array is too long (3 characters for 2 elements)",
         1, "", "char m2[2][2] = { \"abc\", \"d\" };"},
        {"nested-string-int-member", ";", "a string literal can only initialize an array of character type",
         1, "", "struct SI { int a[4]; } si = { \"abc\" };"},
        {"nested-string-designated", ";", "initializer-string for array is too long (3 characters for 2 elements)",
         1, "", "struct SC { char a[2]; } sc = { .a = \"abc\" };"},
        {"nested-string-too-long-block", "char m2[2][2] = { \"abc\", \"d\" }; (void)m2;",
         "initializer-string for array is too long (3 characters for 2 elements)", 1, "\"abc\", \"d\" };"},
        {"nested-string-int-member-block", "struct SI { int a[4]; } si = { \"abc\" }; (void)si;",
         "a string literal can only initialize an array of character type", 1, "\"abc\" }; (void)si;"},
        {"nested-string-static-block", "static char m3[2][2] = { \"d\", \"abc\" }; (void)m3;",
         "initializer-string for array is too long (3 characters for 2 elements)", 1, "\"abc\" }; (void)m3;"},
        // #332: a missing type specifier in a parameter or a member.
        {"no-type-specifier-param", ";", "type specifier missing in declaration (no implicit int in C17)", 1, "",
         "void gp(const x);"},
        {"no-type-specifier-member", ";", "type specifier missing in declaration (no implicit int in C17)", 1, "",
         "struct SX { const m; };"},
        {"no-type-specifier-member-block", "struct SY { volatile m; } sy; (void)sy;",
         "type specifier missing in declaration (no implicit int in C17)", 1, "m; } sy"},
        // #332: a missing type specifier in a type name.
        {"no-type-specifier-sizeof-file", ";", "type specifier missing in declaration (no implicit int in C17)", 1, "", "int tn = sizeof(const);"},
        {"no-type-specifier-sizeof", "int v = sizeof(volatile); (void)v;", "type specifier missing in declaration (no implicit int in C17)", 1, "volatile); (void)v;"},
        {"no-type-specifier-cast", "int v = (int)(const)1; (void)v;", "type specifier missing in declaration (no implicit int in C17)", 1, "const)1;"},
        {"no-type-specifier-cast-pointer", "int *q = (const *)0; (void)q;", "type specifier missing in declaration (no implicit int in C17)", 1, "const *)0;"},
        {"no-type-specifier-alignof", "int v = _Alignof(const); (void)v;", "type specifier missing in declaration (no implicit int in C17)", 1, "const); (void)v;"},
        {"no-type-specifier-compound-literal", "int v = (const){1}; (void)v;", "type specifier missing in declaration (no implicit int in C17)", 1, "const){1};"},
        {"no-type-specifier-generic", "(void)_Generic(x, const: 1, default: 0);", "type specifier missing in declaration (no implicit int in C17)", 1, "const: 1,"},
        // #329: a `static` tentative definition of an array of unknown size,
        // also when another declaration gives the size.
        {"static-array-sized-later", ";", "tentative definition of 'sl' with internal linkage has incomplete array type",
         1, "", "static int sl[]; static int sl[3];"},
        {"static-array-sized-earlier", ";", "tentative definition of 'se' with internal linkage has incomplete array type",
         1, "", "static int se[3]; static int se[];"},
    };
    const std::vector<std::pair<const char*, std::string>> controls = {
        {"case-wide", "switch (l) { case 1: ; case 0x100000001: ; }"},
        {"case-forms", "switch (x) { case 1 + 1: ; case 'a': ; case EA: ; default: ; }"},
        {"default-per-switch", "switch (x) { default: switch (x) { default: ; } }"},
        {"case-nested-switch", "switch (x) { case 1: switch (x) { case 1: ; } }"},
        {"generic-match", "const int c = 1; (void)_Generic(c, int: 1); (void)_Generic(l, long: 1);"
                          " (void)_Generic(d, default: 1);"},
        {"integer-operands", "(void)(x % 2); (void)(l << x); (void)(u & 1); (void)(x | 'a');"
                             " (void)(e ^ 1); _Bool b = 1; (void)(b >> 1);"
                             " x %= 3; l <<= 2; x ^= u; u |= e; x &= 1;"},
        {"vla-goto-out", "{ int a[n]; a[0] = 0; goto M; } M: ;"},
        {"vla-switch-outside", "int a[n]; a[0] = 0; switch (x) { case 1: ; }"},
        {"memory-builtins", "(void)__builtin_wvmcc_memory_size(0); (void)__builtin_wvmcc_memory_size(1 + 1);"},
        {"setjmp-sites", "long e[2]; if (__builtin_setjmp(e)) ; switch (__builtin_setjmp(e)) { default: ; }"
                         " if (!__builtin_setjmp(e)) ; if (__builtin_setjmp(e) == 0) ; __builtin_setjmp(e);"},
        // #320 group B: the valid neighbours of each new check.
        {"pointer-arith", "(void)(p + 1); (void)(1 + p); (void)(p + u); (void)(p - p); (void)(p - 1);"
                          " p += 1; p -= x; (void)(d + 1); (void)(p == 0); (void)(x ? p : 0);"
                          " (void)(x ? d : 1);"},
        {"subscripts", "int a[2] = {0}; (void)a[1]; (void)1[a]; (void)p[u]; (void)p[e]; (void)a[l];"},
        {"address-of", "int a[2] = {0}; struct T { int m; } t = {1}; (void)&*p; (void)&a[0]; (void)&t.m;"
                       " (void)&(&t)->m; (void)&\"ab\"; (void)&(struct T){1}; (void)&x;"},
        {"struct-values", "struct T { int m; } t1 = {1}, t2; t2 = t1; (void)(x ? t1 : t2);"},
        {"arith-relational", "int a[2] = {0}; int *q = p; void *vp = p; (void)(x * 2.0); (void)(e * 2);"
                             " (void)(u / 3); (void)(d / x); (void)(p < q); (void)(a < p); (void)(p >= a);"
                             " (void)(d < x); (void)(p == 0); (void)(0 == p); (void)(p != 0L);"
                             " (void)(p == (void *)0); (void)(a == 0); (void)(p == q); (void)(vp == p);"
                             " (void)(g == 0); (void)(x == d); (void)(p - 1); (void)(a - p); (void)(1 - x);"
                             " (void)((p - a) != 3); (void)((a - p) == 3);"},
        {"complete-types", "struct T { int m; } t = {1}; struct T *q = &t; (void)(q + 1); q++; (void)q->m;"
                           " (void)sizeof(struct T); (void)sizeof(*q); void *v = p; (void)(v == p);"
                           " char *c = v; c++; int (*fp)(void) = 0; (void)(fp == 0); (void)sizeof(v);"},
        {"assign-compat", "int y = 0; long ll = x; int *q = 0; q = 0; q = p; void *v = p; q = v; v = q;"
                          " int *z = (void *)0; char *cs = \"ab\"; int a[2] = {0}; q = a; y = d; d = y;"
                          " _Bool b = p; struct T { int m; } t1 = {1}, t2 = t1; t2 = t1; int (*fp)(int) = 0;"
                          " ll = y; e = 1; x = e; u = 300; extern void hh(int *, long, double, _Bool);"
                          " hh(p, x, x, p); hh(0, 'c', d, 1); hh(a, e, 1, d);"
                          " (void)z; (void)cs; (void)b; (void)fp; (void)ll;"},
        {"qualifier-compat", "const int c = 1; const int *cq = p; cq = &c; const void *cv = &c; cv = cq;"
                             " volatile int *vq = p; const volatile int *cvq = vq; int *const kp = p; int *q = kp;"
                             " typedef const int CI; CI *tq = &c; const CI *tq2 = tq; char *cs = \"ab\";"
                             " (void)cq; (void)cv; (void)cvq; (void)q; (void)tq2; (void)cs;"},
        {"nonscalar-neighbours", "struct B { int b : 3; int c; } s = {1, 2}; typedef int *IP;"
                                 " (void)(x ? p : 0); (void)(x ? d : 1); (void)(void)x; (void)(char)d;"
                                 " (void)(int (*)[2])p; int (*ap)[2] = (int (*)[2])0; (void)ap;"
                                 " (void)sizeof(s.c); (void)sizeof(s.b + 0); (void)sizeof(struct B);"
                                 " (void)_Generic(x, int: 1, int const: 2, int *: 3, int *const: 4, long: 5,"
                                 " char: 6, signed char: 7, unsigned char: 8, IP const: 9, default: 0);"
                                 " (void)_Generic(x, struct { int a; }: 1, struct { int a; }: 2, default: 0);"},
        {"array-sizes", "int a[2], b[n], c[sizeof(double)], s[(int)1.5]; a[0] = b[0] = c[0] = s[0] = 0;"},
        {"switch-integer", "switch (u) { default: ; } switch (e) { default: ; } switch (l) { default: ; }"},
        {"void-values", "extern void h(void); h(); (void)h(); (void)(x ? h() : h()); int y = x; (void)y;"},
        // #320: the valid neighbours of the checks above.
        {"null-constant-compare", "enum { Z }; (void)(p == EA - 1); (void)(p == Z); (void)(p == 0L);"
                                  " (void)(p == (char)0); (void)(p == sizeof(int) - 4); (void)(0 == p);"
                                  " (void)(p == 0 * sizeof p); (void)(x == 0); (void)(p == (void *)0);"},
        {"complete-arith", "int *q = p; ++q; --q; q += 1; q -= 1; (void)(q - p); char *c = (char *)p; ++c;"
                           " c += 2; (void)(c - c); struct T { int m; } t = {1}, *tp = &t; ++tp; tp -= 1;"
                           " (void)(tp - tp); int a[2] = {0}; (void)(a - q); (void)(q - a);"},
        {"deep-qualifier-compat", "int **pp = 0; int *const *a = pp; const int **cp = 0;"
                                  " const int *const *b = cp; const int **c = cp; void *v = pp;"
                                  " void **w = (void **)pp; typedef int *IP; const IP *ip = a;"
                                  " IP const *ip2 = ip; int *const *dd = ip2; const int *k = (const int *)p;"
                                  " int *u2 = (int *)k; (void)b; (void)c; (void)v; (void)w; (void)dd; (void)u2;"},
        {"generic-qualified-assoc", "(void)_Generic(x, const int: 1, volatile int: 2, default: 0);"},
        {"null-from-enum", "enum { Z }; int *q = EA - 1; int *z = Z; int *w = (EA - 1) * 3; q = EA - 1;"
                           " (void)(p == EA - 1); (void)z; (void)w; (void)q;"},
        {"fnptr-null-conversions", "extern int g2(int); void *v = 0; int (*fp)(int) = 0; fp = g2;"
                                   " (void)v; (void)fp; (void)(fp == 0);"},
        // #331: nested string literals that fit, at block scope.
        {"nested-string-init-block", "char m[2][4] = { \"abc\", \"d\" }; struct G { char a[4]; } g = { \"abc\" };"
                                     " char m2[2][3] = { [1] = \"abc\" }; struct P { char *p; } pp = { \"abc\" };"
                                     " static char sm[2][4] = { \"abc\" }; (void)m; (void)g; (void)m2; (void)pp; (void)sm;"},
        // #332: type names with a type specifier.
        {"type-name-specifiers", "typedef int T; int n = sizeof(const int) + sizeof(const T) + _Alignof(int)"
                                 " + (int)(const int)1 + _Generic(x, int: 1, default: 0) + (int){1}"
                                 " + (int)(const T)2 + (int)sizeof(const int *); (void)n;"},
        {"array-member-arith", "struct M { char buf[8]; int m[2][3]; } s = {{0}}; char *q = s.buf + 1;"
                               " (void)(s.buf + 1 != &s.buf[1]); int (*r)[3] = s.m; struct M *ps = &s;"
                               " char *c = ps->buf; (void)q; (void)r; (void)c; (void)sizeof s.buf;"},
        // #320: an element qualifier added through a pointer to an array is accepted.
        {"array-ptr-qualifier-compat", "int a[3][2] = {{0}}; int (*q)[2] = a; const int (*k)[2] = a;"
                                       " const int (*c)[2] = k; const volatile int (*cv)[2] = c; k = q;"
                                       " typedef int A2[2]; const A2 *ta = q; A2 *tb = q; (void)ta; (void)tb;"
                                       " (void)cv;"},
    };
    // #323: valid uses, with file-scope declarations: {name, prefix, body}.
    struct PrefixedControl { const char* name; std::string prefix; std::string body; };
    const std::vector<PrefixedControl> prefixedControls = {
        {"memidx-file-scope", "int g2 __attribute__((wvmcc_memidx(2))); int g14 __attribute__((wvmcc_memidx(14)));",
         "g2 = x; g14 = x;"},
        {"longjmp-only", "long jb[2];", "__builtin_wvmcc_longjmp(jb, 1);"},
        // #327: an attribute after the declarator (#323), and a plain initialized declaration.
        {"declarator-attr-and-init", "int ga __attribute__((unused)) = 5; int gx = 5;",
         "int v __attribute__((unused)) = 5; int w = 5; (void)v; (void)w; (void)ga; (void)gx;"},
        // #320: initializers with static storage duration that convert.
        {"static-init-compat", "int gi; const int gc = 1; int *ga = &gi; int *gz = 0; void *gv = &gi;"
                               " const int *gk = &gc; int garr[3]; int *gp = garr; char *gs = \"ab\";"
                               " int g2(int); int (*gfp)(int) = g2; _Bool gb = &gi; int *gn = (void *)0;"
                               " typedef int *IP; const IP gip = 0; int *const *gpp = &gip;",
         "static int *q = 0; static const int *qc = &gc; static int *qa = garr; (void)q; (void)qc; (void)qa;"},
        // #328: members whose type is complete where they are declared.
        {"member-complete-before", "struct U2; struct U2 { int x; }; struct B2 { struct U2 u; struct U2 *p; };"
                                   " struct B3 { struct U3 { int x; } a; struct U3 b; };"
                                   " struct U4; struct B4 { struct U4 *p; }; struct U4 { int y; };",
         "struct B2 b2 = {{1}, 0}; struct B4 b4 = {0}; (void)b2; (void)b4;"},
        // #330: `static` and qualifiers in a parameter's outermost array derivation.
        {"array-param-qualifiers", "void ga1(int a[const 3][2]); void ga2(int a[static 3][2]);"
                                   " void ga3(int *a[static 3]); void ga4(int a[const static 3]);"
                                   " void ga5(void (*fp)(int a[static 2]));",
         ";"},
        // #331: nested string literals that fit a character array.
        {"nested-string-init", "char gm[2][4] = { \"abc\", \"d\" }; struct GC { char a[4]; } gc = { \"abc\" };"
                               " char gm2[2][3] = { [1] = \"abc\" }; struct GP { char *p; } gpp = { \"abc\" };",
         "(void)gm; (void)gc; (void)gm2; (void)gpp;"},
        // #332: a type specifier present, also through a typedef-name.
        {"type-specifier-present", "typedef int T; void gt(const T x); struct GT { const T m; const int n; };"
                                   " void gr(register int x);",
         "struct GT t = {1, 2}; (void)t;"},
        // #329: complete or non-static array declarations.
        {"array-tentative-legal", "static int sa[3]; extern int ea[]; int ea[3]; int ta[]; static int si[] = {1, 2};",
         "(void)sa; (void)ea; (void)ta; (void)si;"},
    };
    // Valid va_list use, in a variadic function with external linkage.
    const std::vector<std::pair<const char*, std::string>> variadicControls = {
        {"va-ops", "__builtin_va_list ap; __builtin_va_start(ap, n); int v = __builtin_va_arg(ap, int);"
                   " __builtin_va_list c; __builtin_va_copy(c, ap); __builtin_va_end(c); __builtin_va_end(ap); (void)v;"},
        {"va-int-args", "w(1, 2, 3L, 4.0);"},
    };

    // #320: valid return statements, in functions with external linkage.
    struct HeadControl { const char* name; std::string prefix, head, body; };
    const std::vector<HeadControl> returnControls = {
        {"return-int", "", "int r1(int y, double dd, char c)", "if (y) return dd; if (c) return c; return 0;"},
        {"return-ptr", "", "int *r2(int *q, void *v, int a[2])", "if (q) return v; if (v) return a; if (a) return 0; return q;"},
        {"return-struct", "struct S { int a; };", "struct S r3(struct S s)", "return s;"},
        {"return-const-ptr", "", "const char *r5(char *q, const char *k)", "if (q) return q; return k;"},
        {"return-fnptr", "int g2(int);", "int (*r4(int y))(int)", "if (y) return 0; return g2;"},
    };

    int failures = 0;
    for (const auto& row : errors) {
        const std::string head = row.head.empty() ? std::string("static void f") + kParams : row.head;
        std::ofstream(src) << source(head, row.body, row.prefix);
        for (const std::string mode : {"", "-O0 "}) {
            Result r = run(exe + " " + mode + row.mode + " -o " + out + " " + src);
            // codegen's backstops say "internal error: <message>"; only
            // Semantic's own diagnostic counts.
            const int got = count(r.out, "error: " + row.message)
                          - count(r.out, "internal error: " + row.message);
            const int all = count(r.out, "error: ") - count(r.out, "internal error: ");
            if (count(r.out, "internal error: ") > 0) {
                std::cerr << "FAIL: " << row.name << ": an internal error was reported\n" << r.out << "\n";
                ++failures;
            }
            bool ok = r.rc != 0 && got == row.times && all == row.times;
            if (ok && !row.at.empty()) {
                // The column points at row.at in line 3.
                const std::string col = std::to_string(row.body.rfind(row.at) + 1);
                ok = r.out.find(src + ":3:" + col + ": error: " + row.message) != std::string::npos;
            }
            if (!ok) {
                std::cerr << "FAIL: " << row.name << " (" << (mode.empty() ? "default" : "-O0")
                          << "): want " << row.times << " x '" << row.message << "' and no other error"
                          << (row.at.empty() ? "" : " at '" + row.at + "'")
                          << "; rc=" << r.rc << "\n" << r.out << "\n";
                ++failures;
            }
        }
    }
    for (const auto& [name, body] : controls) {
        std::ofstream(src) << source(std::string("void g") + kParams, body);
        for (const std::string mode : {"", "-O0 "}) {
            Result r = run(exe + " " + mode + "-c -o " + out + " " + src);
            if (r.rc != 0 || r.out.find("error") != std::string::npos) {
                std::cerr << "FAIL: control " << name << " (" << (mode.empty() ? "default" : "-O0")
                          << "): want a clean compile; rc=" << r.rc << "\n" << r.out << "\n";
                ++failures;
            }
        }
    }

    for (const auto& c : prefixedControls) {
        std::ofstream(src) << source(std::string("void g") + kParams, c.body, c.prefix);
        for (const std::string mode : {"", "-O0 "}) {
            Result r = run(exe + " " + mode + "-c -o " + out + " " + src);
            if (r.rc != 0 || r.out.find("error") != std::string::npos) {
                std::cerr << "FAIL: control " << c.name << " (" << (mode.empty() ? "default" : "-O0")
                          << "): want a clean compile; rc=" << r.rc << "\n" << r.out << "\n";
                ++failures;
            }
        }
    }

    for (const auto& [name, body] : variadicControls) {
        std::ofstream(src) << source("void g(int n, ...)", body, "void w(int, ...);");
        for (const std::string mode : {"", "-O0 "}) {
            Result r = run(exe + " " + mode + "-c -o " + out + " " + src);
            if (r.rc != 0 || r.out.find("error") != std::string::npos) {
                std::cerr << "FAIL: control " << name << " (" << (mode.empty() ? "default" : "-O0")
                          << "): want a clean compile; rc=" << r.rc << "\n" << r.out << "\n";
                ++failures;
            }
        }
    }

    for (const auto& c : returnControls) {
        std::ofstream(src) << source(c.head, c.body, c.prefix);
        for (const std::string mode : {"", "-O0 "}) {
            Result r = run(exe + " " + mode + "-c -o " + out + " " + src);
            if (r.rc != 0 || r.out.find("error") != std::string::npos) {
                std::cerr << "FAIL: control " << c.name << " (" << (mode.empty() ? "default" : "-O0")
                          << "): want a clean compile; rc=" << r.rc << "\n" << r.out << "\n";
                ++failures;
            }
        }
    }

    std::remove(src.c_str());
    std::remove(out.c_str());
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "diag_before_passes_test: OK (" << errors.size() << " error rows, "
              << controls.size() + variadicControls.size() + prefixedControls.size() + returnControls.size()
              << " controls)\n";
    return 0;
}
