// #312: dead branch elimination removes the branches a constant condition
// makes unreachable, and keeps a branch control can enter other than through
// its condition (a label, a case label of an enclosing switch, a setjmp call).
//
// Each source is parsed and run through Semantic, as the driver does before
// the passes; the pass then runs on the translation unit and the statements
// of the last function's body are inspected.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "opt/DeadBranchElimination.hpp"
#include "opt/PassManager.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

struct Parsed {
    std::shared_ptr<TranslationUnit> tu;
    FunctionDefPtr f;   // the last function definition
    bool changed = false;
};

// Parses `src`, runs Semantic, then the pass (or, with `defaults`, the passes
// addDefaultPasses registers). `f` is null on any error.
static Parsed run(const std::string &src, bool defaults = false) {
    Parsed out;
    const std::string fname = "temp_dead_branch.c";
    std::ofstream(fname) << src;
    Preprocessor pp;
    if (!pp.open(fname)) { check(false, "cannot open " + fname); return out; }
    Lexer lex(pp);
    Parser parser(lex);
    out.tu = parser.parseTranslationUnit();
    Semantic sem(out.tu, false);
    sem.run(parser.getDiagnosticsRef());
    std::remove(fname.c_str());
    for (const auto &d : parser.getDiagnostics()) {
        if (d.severity != Diagnostic::Severity::Error) continue;
        check(false, "test source does not compile: " + d.message + "\n" + src);
        return out;
    }
    if (defaults) {
        opt::PassManager pm;
        opt::addDefaultPasses(pm);
        out.changed = pm.run(*out.tu);
    } else {
        opt::DeadBranchElimination pass;
        out.changed = pass.run(*out.tu);
    }
    for (const auto &ext : out.tu->externals)
        if (auto *fd = std::get_if<FunctionDefPtr>(&ext->decl)) out.f = *fd;
    if (!out.f) check(false, "no function in test source");
    return out;
}

// Body item `i` of `f` as a statement.
static StmtPtr item(const Parsed &p, size_t i) {
    if (!p.f || i >= p.f->body.size()) { check(false, "no body item " + std::to_string(i)); return nullptr; }
    auto *s = std::get_if<StmtPtr>(&p.f->body[i]->item);
    if (!s) { check(false, "body item " + std::to_string(i) + " is not a statement"); return nullptr; }
    return *s;
}

static bool isKind(const StmtPtr &s, Stmt::Kind k) { return s && s->kind == k; }

// The expression of the expression statement `s` (`x = <expr>;` → `<expr>`).
static ExprPtr assignedValue(const StmtPtr &s) {
    if (!isKind(s, Stmt::Kind::Expr)) { check(false, "not an expression statement"); return nullptr; }
    auto e = static_cast<const ExprStmt &>(*s).expr;
    if (!e || e->kind != Expr::Kind::Binary || static_cast<const BinaryExpr &>(*e).op != "=") {
        check(false, "not an assignment");
        return nullptr;
    }
    return static_cast<const BinaryExpr &>(*e).rhs;
}

// The value assigned by `x = <value>;`, when `s` is that statement with an
// integer literal on the right.
static bool assignsLiteral(const StmtPtr &s, long long v) {
    auto rhs = assignedValue(s);
    return rhs && rhs->kind == Expr::Kind::Integer
        && static_cast<const IntegerLiteral &>(*rhs).value == v;
}

// The single statement inside block `s` (`{ x = 1; }`).
static StmtPtr only(const StmtPtr &s) {
    if (!isKind(s, Stmt::Kind::Compound)) { check(false, "not a block"); return nullptr; }
    const auto &items = static_cast<const CompoundStmt &>(*s).items;
    if (items.size() != 1) { check(false, "block does not hold one item"); return nullptr; }
    auto *st = std::get_if<StmtPtr>(&items[0]->item);
    return st ? *st : nullptr;
}

static bool isIntLiteral(const ExprPtr &e, long long v) {
    return e && e->kind == Expr::Kind::Integer && static_cast<const IntegerLiteral &>(*e).value == v;
}

// `e` is `<ident> != 0`.
static bool isNotEqualZeroOf(const ExprPtr &e, const std::string &name) {
    if (!e || e->kind != Expr::Kind::Binary) return false;
    const auto &b = static_cast<const BinaryExpr &>(*e);
    return b.op == "!=" && b.lhs && b.lhs->kind == Expr::Kind::Ident
        && static_cast<const IdentifierExpr &>(*b.lhs).name == name
        && isIntLiteral(b.rhs, 0);
}

int main() {
    {   // if: the branch the condition selects replaces the statement.
        auto p = run(
            "int f(int x) {\n"
            "    if (1) { x = 1; } else { x = 2; }\n"
            "    if (0) { x = 3; } else { x = 4; }\n"
            "    if (0) { x = 5; }\n"
            "    if (1) { x = 6; }\n"
            "    return x;\n"
            "}\n");
        check(p.changed, "if: pass reports no change");
        check(assignsLiteral(only(item(p, 0)), 1), "if (1) S else T -> S");
        check(assignsLiteral(only(item(p, 1)), 4), "if (0) S else T -> T");
        check(isKind(item(p, 2), Stmt::Kind::Empty), "if (0) S -> ;");
        check(assignsLiteral(only(item(p, 3)), 6), "if (1) S -> S");
    }
    {   // Character and floating literals are constant conditions too.
        auto p = run(
            "int f(int x) {\n"
            "    if ('\\0') { x = 1; }\n"
            "    if (0.0) { x = 2; }\n"
            "    if (0.5) { x = 3; } else { x = 4; }\n"
            "    if (L'a') { x = 5; } else { x = 6; }\n"
            "    return x;\n"
            "}\n");
        check(isKind(item(p, 0), Stmt::Kind::Empty), "if ('\\0') S -> ;");
        check(isKind(item(p, 1), Stmt::Kind::Empty), "if (0.0) S -> ;");
        check(assignsLiteral(only(item(p, 2)), 3), "if (0.5) S else T -> S");
        check(assignsLiteral(only(item(p, 3)), 5), "if (L'a') S else T -> S");
    }
    {   // A string literal is a true constant, even "" (it decays to a
        // non-null pointer). Reachable since #319.
        auto p = run(
            "int f(int x) {\n"
            "    if (\"s\") { x = 1; } else { x = 2; }\n"
            "    if (\"\") { x = 3; } else { x = 4; }\n"
            "    while (\"s\") { x = 5; break; }\n"
            "    x = \"s\" && x;\n"
            "    x = \"\" || x;\n"
            "    x = \"s\" ? 6 : 7;\n"
            "    return x;\n"
            "}\n");
        check(assignsLiteral(only(item(p, 0)), 1), "if (\"s\") S else T -> S");
        check(assignsLiteral(only(item(p, 1)), 3), "if (\"\") S else T -> S");
        check(isKind(item(p, 2), Stmt::Kind::While), "while (\"s\") is kept");
        check(isNotEqualZeroOf(assignedValue(item(p, 3)), "x"), "\"s\" && x -> x != 0");
        check(isIntLiteral(assignedValue(item(p, 4)), 1), "\"\" || x -> 1");
        check(isIntLiteral(assignedValue(item(p, 5)), 6), "\"s\" ? 6 : 7 -> 6");
    }
    {   // while (0) and for (I; 0; E): the loop goes, the init clause stays.
        auto p = run(
            "int f(int x) {\n"
            "    while (0) { x = 1; }\n"
            "    for (;0;) { x = 2; }\n"
            "    for (x = 3; 0; x++) { x = 4; }\n"
            "    for (int i = 5; 0; i++) { x = i; }\n"
            "    while (1) { break; }\n"
            "    for (;1;) { break; }\n"
            "    do { x = 6; } while (0);\n"
            "    return x;\n"
            "}\n");
        check(isKind(item(p, 0), Stmt::Kind::Empty), "while (0) S -> ;");
        check(isKind(item(p, 1), Stmt::Kind::Empty), "for (;0;) S -> ;");
        check(assignsLiteral(item(p, 2), 3), "for (x = 3; 0; x++) S -> x = 3;");
        auto block = item(p, 3);
        check(isKind(block, Stmt::Kind::Compound)
                  && static_cast<const CompoundStmt &>(*block).items.size() == 1
                  && std::holds_alternative<DeclarationPtr>(
                         static_cast<const CompoundStmt &>(*block).items[0]->item),
              "for (int i = 5; 0; i++) S -> { int i = 5; }");
        check(isKind(item(p, 4), Stmt::Kind::While), "while (1) is kept");
        check(isKind(item(p, 5), Stmt::Kind::For), "for (;1;) is kept");
        check(isKind(item(p, 6), Stmt::Kind::DoWhile), "do ... while (0) is kept");
    }
    {   // A branch with a label is kept: a goto can enter it.
        auto p = run(
            "int f(int x) {\n"
            "    if (0) { L: x = 1; }\n"
            "    if (1) { x = 2; } else { M: x = 3; }\n"
            "    while (0) { N: x = 4; }\n"
            "    for (;0;) { O: x = 5; }\n"
            "    if (x) goto L; if (x) goto M; if (x) goto N; if (x) goto O;\n"
            "    return x;\n"
            "}\n");
        check(isKind(item(p, 0), Stmt::Kind::If), "if (0) with a label in S is kept");
        check(isKind(item(p, 1), Stmt::Kind::If), "if (1) with a label in T is kept");
        check(isKind(item(p, 2), Stmt::Kind::While), "while (0) with a label is kept");
        check(isKind(item(p, 3), Stmt::Kind::For), "for (;0;) with a label is kept");
    }
    {   // A branch with a case / default label of the enclosing switch is kept.
        auto p = run(
            "int f(int x) {\n"
            "    switch (x) { case 1: if (0) { case 2: x = 1; } }\n"
            "    switch (x) { case 1: if (0) { default: x = 2; } }\n"
            "    switch (x) { case 1: if (0) { switch (x) { case 3: x = 3; } } }\n"
            "    return x;\n"
            "}\n");
        auto caseBody = [&](size_t i) -> StmtPtr {
            auto sw = item(p, i);
            if (!isKind(sw, Stmt::Kind::Switch)) { check(false, "not a switch"); return nullptr; }
            auto first = only(static_cast<const SwitchStmt &>(*sw).body);
            if (!isKind(first, Stmt::Kind::Case)) { check(false, "not a case"); return nullptr; }
            return static_cast<const CaseStmt &>(*first).stmt;
        };
        check(isKind(caseBody(0), Stmt::Kind::If), "if (0) with an outer case is kept");
        check(isKind(caseBody(1), Stmt::Kind::If), "if (0) with an outer default is kept");
        check(isKind(caseBody(2), Stmt::Kind::Empty), "if (0) with an inner switch's case is removed");
    }
    {   // A branch with a setjmp call is kept.
        auto p = run(
            "long buf[2];\n"
            "int f(int x) {\n"
            "    if (0) { if (__builtin_setjmp(buf)) x = 1; }\n"
            "    if (1) { x = 1; } else { if (__builtin_setjmp(buf)) x = 2; }\n"
            "    return x;\n"
            "}\n");
        check(isKind(item(p, 0), Stmt::Kind::If), "if (0) with setjmp in S is kept");
        check(isKind(item(p, 1), Stmt::Kind::If), "if (1) with setjmp in T is kept");
    }
    {   // && and || with a constant left operand.
        auto p = run(
            "int g(void);\n"
            "int f(int x) {\n"
            "    x = 0 && g();\n"
            "    x = 1 || g();\n"
            "    x = 1 && x;\n"
            "    x = 0 || x;\n"
            "    x = x && 0;\n"
            "    return x;\n"
            "}\n");
        check(isIntLiteral(assignedValue(item(p, 0)), 0), "0 && g() -> 0");
        check(isIntLiteral(assignedValue(item(p, 1)), 1), "1 || g() -> 1");
        check(isNotEqualZeroOf(assignedValue(item(p, 2)), "x"), "1 && x -> x != 0");
        check(isNotEqualZeroOf(assignedValue(item(p, 3)), "x"), "0 || x -> x != 0");
        auto kept = assignedValue(item(p, 4));
        check(kept && kept->kind == Expr::Kind::Binary
                  && static_cast<const BinaryExpr &>(*kept).op == "&&",
              "x && 0 is kept (the left operand is not constant)");
    }
    {   // ?: with arms of known arithmetic type.
        auto p = run(
            "int f(int x) {\n"
            "    x = 1 ? 2 : 3;\n"
            "    x = 0 ? 2 : 3;\n"
            "    x = 1 ? 2 : 3.0;\n"
            "    x = 0 ? (char)1 : 2u;\n"
            "    x = 1 ? sizeof(int) : 4;\n"
            "    x = 1 ? x : 3;\n"
            "    x = 1 ? (int *)0 == 0 : 3;\n"
            "    return x;\n"
            "}\n");
        check(isIntLiteral(assignedValue(item(p, 0)), 2), "1 ? 2 : 3 -> 2");
        check(isIntLiteral(assignedValue(item(p, 1)), 3), "0 ? 2 : 3 -> 3");
        auto castOf = [](const ExprPtr &e, std::vector<DeclarationSpecifiers::SimpleTypeSpecifier> specs,
                         Expr::Kind inner) {
            if (!e || e->kind != Expr::Kind::Cast) return false;
            const auto &c = static_cast<const CastExpr &>(*e);
            return c.type && c.type->kind == TypeNode::Kind::Builtin && c.type->simple == specs
                && c.expr && c.expr->kind == inner;
        };
        using S = DeclarationSpecifiers::SimpleTypeSpecifier;
        check(castOf(assignedValue(item(p, 2)), {S::Double}, Expr::Kind::Integer),
              "1 ? 2 : 3.0 -> (double)2");
        check(castOf(assignedValue(item(p, 3)), {S::Unsigned, S::Int}, Expr::Kind::Integer),
              "0 ? (char)1 : 2u -> 2u (as unsigned int)");
        check(castOf(assignedValue(item(p, 4)), {S::Unsigned, S::Long}, Expr::Kind::Sizeof),
              "1 ? sizeof(int) : 4 -> (unsigned long)sizeof(int)");
        auto local = assignedValue(item(p, 5));
        check(local && local->kind == Expr::Kind::Ternary, "1 ? x : 3 is kept (x is a local)");
        auto ptr = assignedValue(item(p, 6));
        check(ptr && ptr->kind == Expr::Kind::Ternary, "1 ? (int *)0 == 0 : 3 is kept (pointer operand)");
    }
    {   // Positions that are not evaluated are left as written.
        auto p = run(
            "int g(void);\n"
            "static int s = 0 && 1;\n"
            "int f(int x) {\n"
            "    x = sizeof(0 && g());\n"
            "    static int t = 1 ? 2 : 3;\n"
            "    return x + s + t;\n"
            "}\n");
        auto szArg = assignedValue(item(p, 0));
        bool kept = szArg && szArg->kind == Expr::Kind::Sizeof
            && static_cast<const SizeofExpr &>(*szArg).expr
            && static_cast<const SizeofExpr &>(*szArg).expr->kind == Expr::Kind::Binary;
        check(kept, "sizeof(0 && g()) is kept");
        auto *decl = p.f ? std::get_if<DeclarationPtr>(&p.f->body[1]->item) : nullptr;
        check(decl && *decl && (*decl)->initializer && *(*decl)->initializer
                  && (*(*decl)->initializer)->expr
                  && (*(*decl)->initializer)->expr->kind == Expr::Kind::Ternary,
              "static int t = 1 ? 2 : 3 is kept");
        check(!p.changed, "pass reports a change in unevaluated / constant positions only");
    }
    {   // addDefaultPasses registers the pass.
        auto p = run(
            "int f(int x) {\n"
            "    if (0) { x = 1; }\n"
            "    return x;\n"
            "}\n", /*defaults=*/true);
        check(p.changed, "default passes report no change");
        check(isKind(item(p, 0), Stmt::Kind::Empty), "default passes: if (0) S -> ;");
    }

    if (failures) return 1;
    std::cout << "dead_branch_elimination_test: OK\n";
    return 0;
}
