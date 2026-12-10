// #321: declaration constraint violations that parse + Semantic accepted.
// Each violation is checked where it was accepted (block scope, file scope, or
// both), and the legal forms next to them must still give no error.
#include <iostream>
#include <fstream>
#include <cstdio>
#include <string>
#include <vector>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static std::vector<Diagnostic> diagnose(const std::string &src) {
    const std::string fname = "temp_sema_decl_constraints.c";
    { std::ofstream ofs(fname); ofs << src; }
    Preprocessor pp;
    if (!pp.open(fname)) { std::remove(fname.c_str()); return {}; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    (void)sem.run(parser.getDiagnosticsRef());
    std::remove(fname.c_str());
    return parser.getDiagnostics();
}

static void dump(const std::string &src, const std::vector<Diagnostic> &diags) {
    std::cerr << "--- source:\n" << src << "--- diagnostics:\n";
    for (const auto &d : diags)
        std::cerr << (d.severity == Diagnostic::Severity::Error ? "error: " : "note: ") << d.message << "\n";
}

int main() {
    const std::string B = "void e(void) { ", E = " }\n";
    struct Bad { const char *row; std::string src; const char *expect; } bad[] = {
        { "A28", B + "extern int a; static int a;" + E, "without linkage follows a declaration with linkage" },
        { "A28", B + "static int a; extern int a;" + E, "with linkage follows a declaration without linkage" },
        { "A28", B + "int a; int a(void);" + E, "with linkage follows a declaration without linkage" },
        { "A29", B + "_Thread_local int x;" + E, "'_Thread_local' at block scope requires 'static' or 'extern'" },
        // The form std-lang-6.7.6.2-04-thread-local used before it became
        // `static _Thread_local int a[n];` (it now tests only the VLA error).
        { "A29", "int f(int n) { _Thread_local int a[n]; return 0; }\n", "'_Thread_local' at block scope requires 'static' or 'extern'" },
        { "A30", B + "long long long x;" + E, "too many 'long' specifiers" },
        { "A30", B + "signed float x;" + E, "'float' combined with another type specifier" },
        { "A30", B + "short double x;" + E, "'double' combined with an incompatible type specifier" },
        { "A31", B + "const x = 0;" + E, "type specifier missing" },
        { "A31", "const x = 0;\n", "type specifier missing" },
        { "A31", "f(void) { return 0; }\n", "type specifier missing" },
        { "A31", "static x;\n", "type specifier missing" },
        { "A31", "typedef const T;\n", "type specifier missing" },
        { "A31", B + "register x = 1;" + E, "type specifier missing" },
        { "A32", B + "_Alignas(3) int x;" + E, "requested alignment is not a positive power of two" },
        { "A32", B + "_Alignas(1) int x;" + E, "is less than the type's natural alignment" },
        { "A32", "_Alignas(1) int x;\n", "is less than the type's natural alignment" },
        { "A32", "struct S { _Alignas(1) int x; };\n", "is less than the type's natural alignment" },
        { "A32", B + "register _Alignas(8) int x;" + E, "_Alignas may not be applied to a typedef, function, or register object" },
        { "A33", B + "int a[static 2];" + E, "'static' in an array declarator is only allowed in a function parameter" },
        { "A33", "int a[static 2];\n", "'static' in an array declarator is only allowed in a function parameter" },
        { "A34", B + "typedef int F(void); F a[2];" + E, "array element type may not be a function type" },
        { "A34", "typedef int F(void); F a[2];\n", "array element type may not be a function type" },
        { "A34", "int a[2](void);\n", "array element type may not be a function type" },
        { "A35", "typedef int A[2]; A g(void);\n", "function return type may not be an array type" },
        { "A35", "typedef int F(void); F g(void);\n", "function return type may not be a function type" },
        { "A35", B + "typedef int A[2]; A g(void);" + E, "function return type may not be an array type" },
        { "A35", "int g(void)[2];\n", "function return type may not be an array type" },
        { "A36", "void g(static int x);\n", "invalid storage-class specifier 'static' on a parameter" },
        { "A36", "int g(extern int x) { return x; }\n", "invalid storage-class specifier 'extern' on a parameter" },
        { "A36", "void g(auto int x);\n", "invalid storage-class specifier 'auto' on a parameter" },
        { "A37", "void g(void, int);\n", "'void' must be the first and only parameter" },
        { "A37", "void g(int, void);\n", "'void' must be the first and only parameter" },
        { "A38", "int g(a, b);\n", "a parameter identifier list may only appear in a function definition" },
        { "A38", B + "int g(a, b);" + E, "a parameter identifier list may only appear in a function definition" },
        { "A39", B + "inline int x;" + E, "function specifier may not appear on a non-function declaration" },
        { "A39", B + "_Noreturn int x;" + E, "function specifier may not appear on a non-function declaration" },
        { "A40", B + "struct T {int a;}; struct T {int a;};" + E, "duplicate tag definition for 'T'" },
        { "A41", B + "enum { E1 = 0x100000000LL };" + E, "is not representable as 'int'" },
        { "A41", "enum { E1 = 0xFFFFFFFFFFFFFFFFull };\n", "18446744073709551615 is not representable as 'int'" },
        { "A41", B + "enum { E1 = 0xFFFFFFFFFFFFFFFFull };" + E, "18446744073709551615 is not representable as 'int'" },
        { "A42", "struct B { int g(void); };\n", "field 'g' declared as a function" },
        { "A42", "struct B { struct U u; };\n", "field 'u' has incomplete type 'struct U'" },
        { "A42", B + "struct B { struct U u; };" + E, "field 'u' has incomplete type 'struct U'" },
        { "A43", "struct B { int a[]; int b; };\n", "is not the last member of the struct" },
        { "A43", "struct B { int a[]; };\n", "in a struct with no other named member" },
        { "A43", "struct B { int n; int a[]; }; struct C { struct B b; int z; };\n", "may not be a member of a struct" },
        { "A44", B + "void v;" + E, "variable has incomplete type 'void'" },
        { "A44", "void v;\n", "variable has incomplete type 'void'" },
        { "A45", B + "char a[2] = \"abc\";" + E, "initializer-string for array is too long" },
        { "A45", "char a[2] = \"abc\";\n", "initializer-string for array is too long" },
        { "A45", B + "int a[4] = \"abc\";" + E, "a string literal can only initialize an array of character type" },
        { "A45", "int a[4] = \"abc\";\n", "a string literal can only initialize an array of character type" },
        { "A46", "static int ga[];\n", "with internal linkage has incomplete array type" },
        { "A46", "static int ga[]; static int ga[3];\n", "with internal linkage has incomplete array type" },
    };
    // Legal neighbours of the rows above: no error at all.
    const std::string good[] = {
        "void g(int a[static 2]);\n",
        "int g(int a[static 2]) { return a[0]; }\n",
        "void g(register int x);\n",
        "int g(a, b) int a; int b; { return a + b; }\n",
        "void g(void (*fp)(int), int n);\n",
        "void g(int, void *p);\n",
        "int ga[];\n",
        "static int gb[] = {1, 2};\n",
        "struct B { int n; int a[]; };\n",
        "union U { struct B { int n; int a[]; } b; int x; };\n",
        "struct U; struct U { int x; }; struct B { struct U u; };\n",
        "struct N { struct N *next; int v; };\n",
        "char s3[3] = \"abc\";\n",
        "char s[] = \"abc\";\n",
        "int w[4] = L\"abc\";\n",
        "_Alignas(16) int x16;\n",
        "_Alignas(0) int x0;\n",
        "struct S { _Alignas(8) int x; };\n",
        "extern void v;\n",
        "_Thread_local int tx;\n",
        "enum { E1 = 0x7fffffff, E2 = -2147483647 - 1, E3 = 5u };\n",
        B + "extern int a; extern int a;" + E,
        B + "int f(void); int f(void);" + E,
        B + "static _Thread_local int x;" + E,
        B + "_Alignas(8) int x;" + E,
        B + "struct T {int a;}; { struct T {int a;}; }" + E,
        B + "struct T {int a;} x, y;" + E,
        B + "enum { E1 = 0x7fffffff };" + E,
        "struct T { int a; }; void h(void) { struct T { int a; }; }\n",
        "void h(int a) { { extern int a; } }\n",
    };
    int failures = 0;
    for (const auto &c : bad) {
        auto diags = diagnose(c.src);
        bool found = false;
        for (const auto &d : diags)
            if (d.severity == Diagnostic::Severity::Error && d.message.find(c.expect) != std::string::npos) found = true;
        if (!found) {
            std::cerr << "FAIL " << c.row << ": expected error containing '" << c.expect << "'\n";
            dump(c.src, diags);
            ++failures;
        }
    }
    for (const auto &src : good) {
        auto diags = diagnose(src);
        bool error = false;
        for (const auto &d : diags)
            if (d.severity == Diagnostic::Severity::Error) error = true;
        if (error) {
            std::cerr << "FAIL legal control rejected\n";
            dump(src, diags);
            ++failures;
        }
    }
    if (failures) std::cerr << failures << " case(s) failed\n";
    return failures ? 1 : 0;
}
