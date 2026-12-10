#include <iostream>
#include <fstream>
#include <cstdio>
#include <vector>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int run_case(const std::string &src, const std::string &expect_substr) {
    const std::string fname = "temp_sema_init.c";
    {
        std::ofstream ofs(fname);
        ofs << src;
    }

    Preprocessor pp;
    if (!pp.open(fname)) { std::remove(fname.c_str()); return 2; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    wvmcc::parser::Semantic sem(tu, false);
    bool sem_ok = sem.run(parser.getDiagnosticsRef()); (void)sem_ok;
    const auto &diags = parser.getDiagnostics();
    bool found = false;
    if (expect_substr.empty()) {
        found = diags.empty(); // empty expected string means: no diagnostics expected
    } else {
        for (const auto &d : diags) {
            if (d.message.find(expect_substr) != std::string::npos) { found = true; break; }
        }
    }
    if (!found) {
        std::cerr << "--- diagnostics for case (source):\n" << src << "\n---\n";
        for (const auto &d : diags) {
            std::cerr << (d.severity==wvmcc::Diagnostic::Severity::Error?"error: ":"note: ") << d.message;
            if (d.span.has_value()) std::cerr << " (line " << d.span->begin.line << ")";
            std::cerr << "\n";
        }
    }
    std::remove(fname.c_str());
    return found ? 0 : 3;
}

int main() {
    struct Case { std::string src; std::string expect; } cases[] = {
        { "int x = {1,2};\n", "too many initializers for scalar" },
        { "struct S { int a; int b; }; struct S s = {1,2,3};\n", "excess elements in initializer" },
        { "char s[] = \"hi\";\n", "" },
        // #216: at block scope a designator naming an aggregate member, then a
        // value without braces, fills that member (brace elision); not excess.
        { "struct In { int x, y; }; struct M { struct In in; int z; };\n"
          "void f(void) { struct M v = { .in = 1, 2, 3 }; }\n", "" },
        { "struct In { int x, y; }; struct M { struct In in; int z; };\n"
          "void f(void) { struct M v[2] = { [0].in = 1, 2, 3 }; }\n", "" },
        // ...while a value past the last member is still reported there.
        { "struct In { int x, y; }; struct M { struct In in; int z; };\n"
          "void f(void) { struct M v = { .z = 1, 2 }; }\n", "excess elements in initializer" },
    };

    for (auto &c : cases) {
        int r = run_case(c.src, c.expect);
        if (r != 0) {
            std::cerr << "case failed for expect='" << c.expect << "'\n";
            return r;
        }
    }

    std::cout << "sema-initialization: OK" << std::endl;
    return 0;
}
