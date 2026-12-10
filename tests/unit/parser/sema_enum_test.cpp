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
    const std::string fname = "temp_sema_enum.c";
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
    sem.run(parser.getDiagnosticsRef());
    const auto &diags = parser.getDiagnostics();
    bool found = false;
    for (const auto &d : diags) {
        if (d.message.find(expect_substr) != std::string::npos) { found = true; break; }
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

// #241 — a declaration that uses an existing enum type by tag is a reference,
// not a duplicate definition. Each of these must NOT emit "duplicate enum tag".
static int run_ok_case(const std::string &src) {
    const std::string fname = "temp_sema_enum.c";
    { std::ofstream ofs(fname); ofs << src; }
    Preprocessor pp;
    if (!pp.open(fname)) { std::remove(fname.c_str()); return 2; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    wvmcc::parser::Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    const auto &diags = parser.getDiagnostics();
    for (const auto &d : diags) {
        if (d.severity == wvmcc::Diagnostic::Severity::Error &&
            d.message.find("duplicate enum tag") != std::string::npos) {
            std::cerr << "unexpected 'duplicate enum tag' for:\n" << src << "\n";
            std::remove(fname.c_str());
            return 4;
        }
    }
    std::remove(fname.c_str());
    return 0;
}

int main() {
    struct Case { std::string src; std::string expect; } cases[] = {
        { "enum E { A, A };\n", "duplicate enumerator" },
        { "enum E { B = 1, C = (1/0) };\n", "enumerator value must be an integer constant expression" },
        // #241 control: a real second definition is still rejected.
        { "enum E { A, B };\nenum E { C };\n", "duplicate enum tag definition for 'E'" },
        // C 6.7.2.3p3 (PM ruling on #241): forward reference before completion
        // is an error at the tag — must not regress once the spurious duplicate
        // diagnostic is gone.
        { "enum E e;\nenum E { A, B };\n", "before its type is complete" },
        // C 6.7.2.3p3: bare enum forward declaration (`enum F;`) is also rejected.
        { "enum F;\n", "before its type is complete" }
    };

    for (auto &c : cases) {
        int r = run_case(c.src, c.expect);
        if (r != 0) {
            std::cerr << "case failed for expect='" << c.expect << "'\n";
            return r;
        }
    }

    // #241 — legitimate uses of an existing enum type must NOT be flagged as a
    // duplicate tag definition. Each is a reference to the already-complete type,
    // with or without an initializer, static or not, file and block scope, as a
    // parameter and return type.
    struct OkCase { std::string src; } ok_cases[] = {
        { "enum E { A, B };\nenum E e2 = B;\nint main(void){return e2;}\n" },   // file-scope + init (issue repro)
        { "enum E { A, B };\nenum E e2;\nint main(void){return 0;}\n" },         // file-scope no init
        { "enum E { A, B };\nstatic enum E e = A;\nint main(void){return 0;}\n" },// static (issue repro)
        { "enum E { A, B };\nint main(void){ enum E v = B; return v; }\n" },      // block scope
        { "enum E { A, B };\nint f(enum E e); int g(){return 0;}\n" },            // as a parameter
        { "enum E { A, B };\nenum E h(void){return A;}\nint main(void){return 0;}\n" }// as return type
    };

    for (auto &c : ok_cases) {
        int r = run_ok_case(c.src);
        if (r != 0) {
            std::cerr << "ok-case failed (unexpected duplicate-enum-tag):\n" << c.src << "\n";
            return r;
        }
    }

    std::cout << "sema-enum: OK" << std::endl;
    return 0;
}
