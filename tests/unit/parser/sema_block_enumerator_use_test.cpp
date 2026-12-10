// #173 (Owner 2026-10-26): a use of an enumeration constant declared in an
// enclosing block is not an identifier needing an external definition, so the
// end-of-TU warning "identifier 'X' used but no external definition in this
// translation unit" must not fire for it. The warning must still fire where it
// is meant to: a block-scope `extern` object that is used but never defined in
// the TU. A name used outside the block whose enumerator it was is undeclared
// there; since #215 that is the error "use of undeclared identifier" (host cc
// reports the same), not the warning.
//
// The standard-suite harness cannot assert that a warning is absent, so this
// runs the real Preprocessor/Lexer/Parser/Semantic on each source and checks
// the diagnostics list both ways.
#include <iostream>
#include <fstream>
#include <cstdio>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static const char *kWarning = "used but no external definition";
static const char *kUndeclared = "use of undeclared identifier";

// Returns how many diagnostics mention `name` with `text`, or -1.
static int count_messages(const std::string &src, const std::string &name, const char *text) {
    const std::string fname = "temp_sema_block_enumerator_use.c";
    { std::ofstream ofs(fname); ofs << src; }
    Preprocessor pp;
    if (!pp.open(fname)) { std::remove(fname.c_str()); return -1; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    (void)sem.run(parser.getDiagnosticsRef());
    int n = 0;
    for (const auto &d : parser.getDiagnostics())
        if (d.message.find(text) != std::string::npos
            && d.message.find("'" + name + "'") != std::string::npos) ++n;
    std::remove(fname.c_str());
    return n;
}

int main() {
    // expectWarning: whether the warning must fire; expectUndeclared: whether
    // the undeclared-identifier error must fire (#215).
    struct Case { const char *src; const char *name; bool expectWarning; bool expectUndeclared; } cases[] = {
        // w1-w3: function-local enumeration constants, used in scope.
        { "int main(void) { enum { A = 2, B = 7 }; return A + B == 9 ? 0 : 1; }\n", "A", false, false },
        { "int main(void) { enum { A = 2, B = 7 }; return A + B == 9 ? 0 : 1; }\n", "B", false, false },
        { "int main(void) { enum { A = 2, B = A * 5 }; return B == 10 ? 0 : 1; }\n", "B", false, false },
        { "int main(void) { enum { A = 2, B = A * 5 }; return A == 2 ? 0 : 1; }\n", "A", false, false },
        // In a nested block, used from a deeper block.
        { "int f(void) { enum { C = 1 }; { { return C; } } }\n", "C", false, false },
        // Positive control (what the warning is for): an object with
        // external linkage, declared at block scope, used, never defined.
        { "int main(void) { extern int ext_x; return ext_x; }\n", "ext_x", true, false },
        // Scope: outside its block the enumerator name is not declared.
        { "int main(void) { { enum { B = 7 }; } return B; }\n", "B", false, true },
    };
    int failures = 0;
    for (const auto &c : cases) {
        int n = count_messages(c.src, c.name, kWarning);
        int u = count_messages(c.src, c.name, kUndeclared);
        bool ok = n >= 0 && u >= 0 && ((n > 0) == c.expectWarning)
            && ((u > 0) == c.expectUndeclared);
        if (!ok) {
            ++failures;
            std::cerr << "FAIL: '" << c.name << "' expected " << (c.expectWarning ? "a" : "no")
                      << " warning and " << (c.expectUndeclared ? "an" : "no")
                      << " undeclared-identifier error, got " << n << " and " << u
                      << " in:\n" << c.src;
        }
    }
    return failures == 0 ? 0 : 1;
}
