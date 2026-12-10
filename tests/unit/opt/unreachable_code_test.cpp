// #313: the unreachable code pass removes the statements after a return /
// break / continue / goto of the same block, keeps the statement that carries
// a label, case or default and everything after it, and keeps declarations.
//
// Each source is parsed and run through Semantic, as the driver does before
// the passes. A block is compared as a shape string: an expression statement
// `x = N` is written as N, a declaration as D, return / break / continue /
// goto as R / B / C / G, a label as L:, case as K:, default as F:, a block as
// {...}, and if / while / switch as I / W / S followed by their body.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "opt/UnreachableCode.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// Parses `src` and runs Semantic; null on any error.
static TranslationUnitPtr parse(const std::string &src) {
    const std::string fname = "temp_unreachable_code.c";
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
    return tu;
}

static std::string shape(const StmtPtr &s);

static std::string shape(const std::vector<BlockItemPtr> &items) {
    std::string out;
    for (const auto &bi : items) {
        if (!out.empty()) out += ' ';
        if (!bi) { out += '?'; continue; }
        if (auto *st = std::get_if<StmtPtr>(&bi->item)) out += shape(*st);
        else if (std::get_if<DeclarationPtr>(&bi->item)) out += 'D';
        else out += 'A';
    }
    return out;
}

static std::string shape(const StmtPtr &s) {
    if (!s) return "?";
    using K = Stmt::Kind;
    switch (s->kind) {
    case K::Expr: {
        auto e = static_cast<const ExprStmt &>(*s).expr;
        if (e && e->kind == Expr::Kind::Binary) {
            auto rhs = static_cast<const BinaryExpr &>(*e).rhs;
            if (rhs && rhs->kind == Expr::Kind::Integer)
                return std::to_string(static_cast<const IntegerLiteral &>(*rhs).value);
        }
        return "E";
    }
    case K::Return: return "R";
    case K::Break: return "B";
    case K::Continue: return "C";
    case K::Goto: return "G";
    case K::Empty: return ";";
    case K::Label: return "L:" + shape(static_cast<const LabelStmt &>(*s).stmt);
    case K::Case: return "K:" + shape(static_cast<const CaseStmt &>(*s).stmt);
    case K::Default: return "F:" + shape(static_cast<const DefaultStmt &>(*s).stmt);
    case K::Compound: return "{" + shape(static_cast<const CompoundStmt &>(*s).items) + "}";
    case K::If: return "I" + shape(static_cast<const IfStmt &>(*s).thenStmt);
    case K::While: return "W" + shape(static_cast<const WhileStmt &>(*s).body);
    case K::Switch: return "S" + shape(static_cast<const SwitchStmt &>(*s).body);
    case K::For: return "O" + shape(static_cast<const ForStmt &>(*s).body);
    case K::DoWhile: return "Do" + shape(static_cast<const DoWhileStmt &>(*s).body);
    }
    return "?";
}

// Runs the pass over `src`, whose last function is `f`, and compares the shape
// of f's body with `want`. Also checks the pass reports a change exactly when
// the body changed, and that a second run changes nothing.
static void expect(const std::string &what, const std::string &src, const std::string &want) {
    auto tu = parse(src);
    if (!tu) { check(false, what + ": no translation unit"); return; }
    FunctionDefPtr f;
    for (const auto &ext : tu->externals)
        if (auto *fd = std::get_if<FunctionDefPtr>(&ext->decl)) f = *fd;
    if (!f) { check(false, what + ": no function"); return; }
    const std::string before = shape(f->body);
    opt::UnreachableCodeElimination pass;
    const bool changed = pass.run(*tu);
    const std::string got = shape(f->body);
    check(got == want, what + ": got \"" + got + "\", want \"" + want + "\"");
    check(changed == (before != got), what + ": reported change does not match");
    check(!pass.run(*tu), what + ": second run reports a change");
}

int main() {
    // Removed statements.
    expect("after return",
        "int f(int x) { x = 1; return x; x = 2; x = 3; }",
        "1 R");
    expect("after break, in a loop body",
        "int f(int x) { while (x) { x = 1; break; x = 2; } return x; }",
        "W{1 B} R");
    expect("after continue, in a loop body",
        "int f(int x) { while (x) { continue; x = 2; } return x; }",
        "W{C} R");
    expect("after goto, up to its label",
        "int f(int x) { goto L; x = 2; if (x) x = 3; L: x = 4; return x; }",
        "G L:4 R");
    expect("a switch with only its own cases is removed",
        "int f(int x) { return x; switch (x) { case 1: x = 1; default: x = 2; } x = 3; }",
        "R");
    expect("in a nested block",
        "int f(int x) { if (x) { return 1; x = 2; } return x; }",
        "I{R} R");
    expect("several regions in one block",
        "int f(int x) { return x; x = 1; L: x = 2; return x; x = 3; M: x = 4; return x; }",
        "R L:2 R L:4 R");

    // Kept because of a label, case or default.
    expect("label nested inside the statement",
        "int f(int x) { return x; x = 1; if (x) { while (x) { M: x = 2; } } x = 3; return x; }",
        "R I{W{L:2}} 3 R");
    expect("case and default of the switch",
        "int f(int x) {\n"
        "    switch (x) { case 1: x = 1; break; x = 2; case 2: x = 3; break; x = 4; default: x = 5; }\n"
        "    return x;\n"
        "}",
        "S{K:1 B K:3 B F:5} R");
    expect("case nested inside a block of the switch",
        "int f(int x) { switch (x) { case 1: x = 1; break; x = 2; { x = 3; case 2: x = 4; } x = 5; } return x; }",
        "S{K:1 B {3 K:4} 5} R");

    // Declarations are kept; only statements are removed.
    expect("declarations in the removed region",
        "int f(int x) { return x; int y; y = 1; _Static_assert(1, \"\"); L: y = 2; return y; }",
        "R D A L:2 R");

    // Only return / break / continue / goto end reachability.
    expect("a _Noreturn call does not",
        "_Noreturn void g(void);\n"
        "int f(int x) { g(); x = 1; return x; }",
        "E 1 R");

    if (failures) return 1;
    std::cout << "unreachable_code_test: OK\n";
    return 0;
}
