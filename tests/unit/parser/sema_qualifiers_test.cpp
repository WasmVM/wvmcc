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

// `expect_line`/`expect_col` of 0 mean "do not check the location". When set,
// the matched diagnostic must report exactly there: a declaration diagnostic
// with no parser-assigned span renders as `0:0` with no source line at all, so
// the location is worth pinning, not just the message.
static int run_case(const std::string &src, const std::string &expect_substr, bool expect_present,
                    int expect_line = 0, int expect_col = 0) {
    const std::string fname = "temp_sema_qual.c";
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
    int gotLine = 0, gotCol = 0;
    for (const auto &d : diags) {
        if (d.message.find(expect_substr) != std::string::npos) {
            found = true;
            if (d.span.has_value()) { gotLine = d.span->begin.line; gotCol = d.span->begin.column; }
            break;
        }
    }
    bool locOk = true;
    if (found && expect_line) {
        locOk = (gotLine == expect_line && gotCol == expect_col);
        if (!locOk) {
            std::cerr << "location mismatch for '" << expect_substr << "': expected "
                      << expect_line << ":" << expect_col << ", got " << gotLine << ":" << gotCol << "\n";
        }
    }
    if (found != expect_present || !locOk) {
        std::cerr << "--- diagnostics for case (source):\n" << src << "\n---\n";
        for (const auto &d : diags) {
            std::cerr << (d.severity==wvmcc::Diagnostic::Severity::Error?"error: ":"note: ") << d.message;
            if (d.span.has_value()) std::cerr << " (line " << d.span->begin.line << ")";
            std::cerr << "\n";
        }
    }
    std::remove(fname.c_str());
    if (found != expect_present) return 3;
    return locOk ? 0 : 4;
}

int main() {
    struct Case { std::string src; std::string expect; bool present; int line = 0; int col = 0; } cases[] = {
        { "int f(); const int f();\n", "qualifiers differ", true },
        { "int x; const int x;\n", "qualifiers differ", true },
        { "_Atomic(int) a; const _Atomic(int) a;\n", "qualifiers differ", true },
        // 6.7.3p10 (issue #118): a qualifier in the declaration-specifiers
        // qualifies the type the specifiers name, not the type the declarator
        // derives from it. A bodyless declaration with a qualified return type
        // puts no qualifier on the function type, so it must be accepted.
        { "const char *strerror(int);\n", "qualifiers on function type", false },
        { "const int f(void);\n", "qualifiers on function type", false },
        { "volatile char *f(void);\n", "qualifiers on function type", false },
        { "const char *g, *h(int);\n", "qualifiers on function type", false },
        { "typedef const char *S;\nS h(void);\n", "qualifiers on function type", false },
        // ...but a specifier-list that *names* a function type (only a
        // typedef-name can) is qualified whatever the declarator derives, so
        // these stay diagnosed. Without them the case above could be passed by
        // deleting the check rather than narrowing it.
        // Location pinned: the parser must give the declaration a span, or this
        // renders as `0:0` with no source line and no caret.
        { "typedef int F(void);\nconst F g;\n", "qualifiers on function type", true, 2, 9 },

        // #119 — the same rule at block scope. Both halves must be rejected:
        // a file-scope typedef used inside a function, and a typedef declared
        // in the block itself (which needs the block-scope typedef stack).
        { "typedef int F(void);\nvoid x(void){ const F g; (void)0; }\n",
          "qualifiers on function type", true },
        { "void x(void){ typedef int F(void); const F g; (void)0; }\n",
          "qualifiers on function type", true },
        // Declared in an enclosing block, used in a nested one.
        { "void x(void){ typedef int F(void); { const F g; (void)0; } }\n",
          "qualifiers on function type", true },
        // A chain of block-scope typedefs still resolves to the function type.
        { "void x(void){ typedef int F(void); typedef F G; const G g; (void)0; }\n",
          "qualifiers on function type", true },
        // Any qualifier, not just const.
        { "typedef int F(void);\nvoid x(void){ volatile F g; (void)0; }\n",
          "qualifiers on function type", true },

        // #119 negative controls — these must NOT be diagnosed, or the block
        // scope check is over-broad in exactly the way #118 was.
        // A qualified *return* type on a block-scope prototype.
        { "void x(void){ const char *f(int); (void)f; }\n",
          "qualifiers on function type", false },
        // A block-scope typedef of an *object* type.
        { "void x(void){ typedef int T; const T a = 1; (void)a; }\n",
          "qualifiers on function type", false },
        // Shadowing: the block-scope typedef names an object type and must win
        // over the file-scope function typedef of the same name.
        { "typedef int F(void);\nvoid x(void){ typedef int F; const F a = 1; (void)a; }\n",
          "qualifiers on function type", false },
        // A block-scope typedef must not leak out of its scope.
        { "void x(void){ typedef int F(void); (void)0; }\ntypedef int G;\nconst G b = 1;\n",
          "qualifiers on function type", false },
        { "typedef int F(void);\nconst F *p;\n", "qualifiers on function type", true },
        { "typedef int F(void);\nvolatile F g;\n", "qualifiers on function type", true },
        { "typedef int F(void);\ntypedef F G;\nconst G g;\n", "qualifiers on function type", true }
    };

    for (auto &c : cases) {
        int r = run_case(c.src, c.expect, c.present, c.line, c.col);
        if (r != 0) {
            std::cerr << "case failed for expect='" << c.expect << "' present=" << c.present << "\n";
            return r;
        }
    }

    std::cout << "sema-qualifiers: OK" << std::endl;
    return 0;
}
