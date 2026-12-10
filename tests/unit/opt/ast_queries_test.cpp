// #315: hasInteriorEntry reports a label, a case / default of a switch outside
// the subtree, or a setjmp call inside a statement, and nothing else.
//
// Each source is parsed and run through Semantic, as the driver does before
// the passes; the statements queried are taken from the parsed function body.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "opt/AstQueries.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// Parses `src` (one function `f`) and runs Semantic; null on any error.
static FunctionDefPtr parseFunction(const std::string &src) {
    const std::string fname = "temp_ast_queries.c";
    std::ofstream(fname) << src;
    Preprocessor pp;
    if (!pp.open(fname)) { check(false, "cannot open " + fname); return nullptr; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    std::remove(fname.c_str());
    for (const auto &d : parser.getDiagnostics()) {
        if (d.severity != Diagnostic::Severity::Error) continue;
        check(false, "test source does not compile: " + d.message + "\n" + src);
        return nullptr;
    }
    for (const auto &ext : tu->externals)
        if (auto *fd = std::get_if<FunctionDefPtr>(&ext->decl)) return *fd;
    check(false, "no function in test source");
    return nullptr;
}

// The statement that is body item `i` of `f`.
static StmtPtr item(const FunctionDefPtr &f, size_t i) {
    if (!f || i >= f->body.size()) return nullptr;
    auto *s = std::get_if<StmtPtr>(&f->body[i]->item);
    return s ? *s : nullptr;
}

// The then-branch of the `if` that is body item `i` of `f`.
static StmtPtr thenOf(const FunctionDefPtr &f, size_t i) {
    auto s = item(f, i);
    if (!s || s->kind != Stmt::Kind::If) { check(false, "item is not an if"); return nullptr; }
    return static_cast<const IfStmt &>(*s).thenStmt;
}

// The first statement of the switch body that is body item `i` of `f`.
static StmtPtr firstInSwitch(const FunctionDefPtr &f, size_t i) {
    auto s = item(f, i);
    if (!s || s->kind != Stmt::Kind::Switch) { check(false, "item is not a switch"); return nullptr; }
    auto body = static_cast<const SwitchStmt &>(*s).body;
    if (!body || body->kind != Stmt::Kind::Compound) { check(false, "switch body is not a block"); return nullptr; }
    const auto &items = static_cast<const CompoundStmt &>(*body).items;
    auto *st = items.empty() ? nullptr : std::get_if<StmtPtr>(&items[0]->item);
    return st ? *st : nullptr;
}

static void expect(const StmtPtr &s, bool want, const std::string &what) {
    check(s != nullptr, what + ": statement not found");
    if (!s) return;
    check(opt::hasInteriorEntry(s) == want,
          what + ": want " + (want ? "true" : "false"));
}

int main() {
    check(!opt::hasInteriorEntry(nullptr), "null statement");

    {   // Labels, anywhere below the statement; none in a plain block.
        auto f = parseFunction(
            "int f(int x) {\n"
            "    if (x) { x = 1; }\n"
            "    if (x) { L: x = 2; }\n"
            "    if (x) { while (x) { if (x) { M: ; } } }\n"
            "    if (x) { switch (x) { case 1: N: ; } }\n"
            "    goto L; goto M; goto N;\n"
            "    return x;\n"
            "}\n");
        expect(thenOf(f, 0), false, "block without labels");
        expect(thenOf(f, 1), true, "label in the block");
        expect(thenOf(f, 2), true, "label nested in loops and ifs");
        expect(thenOf(f, 3), true, "label inside an inner switch");
    }
    {   // case / default: an enclosing switch's count, an inner switch's do not.
        auto f = parseFunction(
            "int f(int x, int y) {\n"
            "    switch (x) { case 1: if (y) { case 2: y = 1; } }\n"
            "    switch (x) { case 1: if (y) { default: y = 2; } }\n"
            "    switch (x) { case 1: if (y) { switch (y) { case 3: break; default: break; } } }\n"
            "    switch (x) { default: y = 3; }\n"
            "    return y;\n"
            "}\n");
        auto thenInCase = [&](size_t i) -> StmtPtr {
            auto first = firstInSwitch(f, i);   // `case 1: if (...) {...}`
            if (!first || first->kind != Stmt::Kind::Case) { check(false, "not a case"); return nullptr; }
            auto ifs = static_cast<const CaseStmt &>(*first).stmt;
            if (!ifs || ifs->kind != Stmt::Kind::If) { check(false, "not an if"); return nullptr; }
            return static_cast<const IfStmt &>(*ifs).thenStmt;
        };
        expect(thenInCase(0), true, "case of the enclosing switch");
        expect(thenInCase(1), true, "default of the enclosing switch");
        expect(thenInCase(2), false, "case and default of an inner switch");
        expect(firstInSwitch(f, 3), true, "the default statement itself");
    }
    {   // setjmp calls, in a condition or as an expression statement. (#317:
        // a setjmp in a declaration's initializer is outside 7.13.1.1p4 and is
        // rejected by Semantic, so it never reaches the passes.)
        auto f = parseFunction(
            "long buf[2];\n"
            "int g(long *b);\n"
            "int f(int x) {\n"
            "    if (x) { if (__builtin_setjmp(buf)) x = 1; }\n"
            "    if (x) { (void)__builtin_setjmp(buf); }\n"
            "    if (x) { x = g(buf); }\n"
            "    return x;\n"
            "}\n");
        expect(thenOf(f, 0), true, "setjmp in a condition");
        expect(thenOf(f, 1), true, "setjmp as an expression statement");
        expect(thenOf(f, 2), false, "a call that is not setjmp");
    }

    if (failures) return 1;
    std::cout << "ast_queries_test: OK\n";
    return 0;
}
