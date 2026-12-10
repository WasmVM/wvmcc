// #310: AstRewriter reaches every expression and statement position, tells a
// pass what each position is, follows type trees unless told not to, stops on
// self-referencing types, and makes a replacement assigned to a slot stick.
//
// Each case parses a source and runs Semantic on it, as the driver does
// before the passes.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "opt/AstRewriter.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;
using Ctx = wvmcc::opt::AstRewriter::Context;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

static const char *ctxName(Ctx c) {
    switch (c) {
    case Ctx::Evaluated: return "Evaluated";
    case Ctx::Unevaluated: return "Unevaluated";
    case Ctx::Constant: return "Constant";
    case Ctx::ArrayBound: return "ArrayBound";
    }
    return "?";
}

// Parses `src` and runs Semantic on it; null (and a failure) on any error.
static TranslationUnitPtr parse(const std::string &src) {
    const std::string fname = "temp_ast_rewriter.c";
    std::ofstream(fname) << src;
    Preprocessor pp;
    if (!pp.open(fname)) { check(false, "cannot open " + fname); return nullptr; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    std::remove(fname.c_str());
    bool ok = true;
    for (const auto &d : parser.getDiagnostics()) {
        if (d.severity != Diagnostic::Severity::Error) continue;
        std::cerr << "error in test source: " << d.message << "\n";
        ok = false;
    }
    check(ok, "test source does not compile");
    return ok ? tu : nullptr;
}

// Records the context of every integer literal and counts statements.
struct Recorder : wvmcc::opt::AstRewriter {
    explicit Recorder(bool types = true) { visitTypeTrees_ = types; }
    std::map<long long, std::vector<Ctx>> literals;
    std::vector<Stmt::Kind> stmts;
    void rewriteExpr(ExprPtr &slot, Ctx ctx) override {
        if (slot->kind == Expr::Kind::Integer)
            literals[static_cast<IntegerLiteral &>(*slot).value].push_back(ctx);
    }
    void rewriteStmt(StmtPtr &slot) override { stmts.push_back(slot->kind); }
};

static void contexts() {
    auto tu = parse(
        "enum E { A = 11 };\n"
        "struct S { int b : 12; };\n"
        "_Static_assert(13, \"m\");\n"
        "static int g = 14;\n"
        "int arr[15];\n"
        "_Alignas(16) int al;\n"
        "int f(int x) {\n"
        "    int y = 17;\n"
        "    static int z = 18;\n"
        "    int s = sizeof(x + 19);\n"
        "    switch (x) { case 20: break; }\n"
        "    int a[21];\n"
        "    int d[30] = { [26] = 27 };\n"
        "    long p = (long)(int (*)[25])0;\n"
        "    return _Generic(23, int: 24) + y + z + s + a[0] + d[0] + (int)p;\n"
        "}\n");
    if (!tu) return;
    Recorder r;
    r.walk(*tu);
    const std::map<long long, Ctx> want = {
        {11, Ctx::Constant},    {12, Ctx::Constant},   {13, Ctx::Constant},
        {14, Ctx::Constant},    {15, Ctx::ArrayBound}, {16, Ctx::Constant},
        {17, Ctx::Evaluated},   {18, Ctx::Constant},   {19, Ctx::Unevaluated},
        {20, Ctx::Constant},    {21, Ctx::ArrayBound}, {23, Ctx::Unevaluated},
        {24, Ctx::Evaluated},   {25, Ctx::ArrayBound}, {26, Ctx::Constant},
        {27, Ctx::Evaluated},   {30, Ctx::ArrayBound},
    };
    for (const auto &[value, ctx] : want) {
        auto it = r.literals.find(value);
        check(it != r.literals.end(), "literal " + std::to_string(value) + " not visited");
        if (it == r.literals.end()) continue;
        for (Ctx got : it->second)
            check(got == ctx, "literal " + std::to_string(value) + ": got " + ctxName(got)
                                  + ", want " + ctxName(ctx));
    }
}

// The bound in `(int (*)[25])0` is held by the cast's abstract declarator and
// by its type tree; without type trees only the declarator's slot is visited.
static void typeTrees() {
    auto tu = parse("long f(void) { return (long)(int (*)[25])0; }\n");
    if (!tu) return;
    Recorder with(true), without(false);
    with.walk(*tu);
    without.walk(*tu);
    const size_t a = with.literals[25].size(), b = without.literals[25].size();
    check(b >= 1, "bound 25 not visited without type trees");
    check(a > b, "type tree not walked: bound 25 visited " + std::to_string(a)
                     + " times with type trees, " + std::to_string(b) + " without");
}

// A struct that points to itself is walked once and the walk ends.
static void selfReference() {
    auto tu = parse(
        "struct N { struct N *next; int v[31]; };\n"
        "int h(void) { return (int)sizeof(struct N) + (int)sizeof((struct N *)0); }\n");
    if (!tu) return;
    Recorder r;
    r.walk(*tu);
    check(!r.literals[31].empty(), "member bound 31 not visited");
}

// Statements are reported after the positions below them.
static void statements() {
    auto tu = parse("int k(int x) { if (x) return 1; while (0) ; return 2; }\n");
    if (!tu) return;
    Recorder r;
    r.walk(*tu);
    using K = Stmt::Kind;
    const std::vector<K> want = {K::Return, K::If, K::Empty, K::While, K::Return};
    check(r.stmts == want, "statements: got " + std::to_string(r.stmts.size())
                               + " in an unexpected order");
}

// A replacement assigned to the slot is what the tree holds afterwards.
struct Replace40 : wvmcc::opt::AstRewriter {
    void rewriteExpr(ExprPtr &slot, Ctx) override {
        if (slot->kind != Expr::Kind::Integer) return;
        if (static_cast<IntegerLiteral &>(*slot).value != 40) return;
        auto lit = make_ast<IntegerLiteral>();
        lit->kind = Expr::Kind::Integer;
        lit->span = slot->span;
        lit->value = 41;
        lit->raw = "41";
        slot = lit;
    }
};

static void replacement() {
    auto tu = parse("int q(void) { return 40; }\n");
    if (!tu) return;
    Replace40 rw;
    rw.walk(*tu);
    Recorder r;
    r.walk(*tu);
    check(r.literals.count(40) == 0, "literal 40 still in the tree");
    check(r.literals.count(41) == 1, "replacement 41 not in the tree");
}

int main() {
    contexts();
    typeTrees();
    selfReference();
    statements();
    replacement();
    if (failures) return 1;
    std::cout << "ast_rewriter_test: OK\n";
    return 0;
}
