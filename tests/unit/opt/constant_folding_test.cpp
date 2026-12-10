// #311: ConstantFolding replaces an operator or cast over literals with one
// literal of the expression's C type, and leaves alone what must keep its
// run-time behaviour (a trap, a conversion codegen does differently from C) or
// what is not evaluated at run time.
//
// Each case parses `int f(void) { return EXPR; }`, runs Semantic, runs the
// pass, and inspects the returned expression.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "opt/AstRewriter.hpp"
#include "opt/ConstantFolding.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

static TranslationUnitPtr parse(const std::string &src) {
    const std::string fname = "temp_constant_folding.c";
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
    check(ok, "test source does not compile: " + src);
    return ok ? tu : nullptr;
}

// The value of the first `return` in the last function of `tu`.
static ExprPtr returned(TranslationUnit &tu) {
    for (auto it = tu.externals.rbegin(); it != tu.externals.rend(); ++it) {
        auto *f = std::get_if<FunctionDefPtr>(&(*it)->decl);
        if (!f || !*f) continue;
        for (auto &bi : (*f)->body) {
            auto *s = std::get_if<StmtPtr>(&bi->item);
            if (s && *s && (*s)->kind == Stmt::Kind::Return)
                return *static_cast<ReturnStmt &>(**s).value;
        }
    }
    return nullptr;
}

// Folds `return EXPR;` and returns the result (null, and a failure, if the
// source does not compile).
static ExprPtr fold(const std::string &expr, bool *changed = nullptr) {
    auto tu = parse("int f(void) { return " + expr + "; }\n");
    if (!tu) return nullptr;
    opt::ConstantFolding pass;
    const bool c = pass.run(*tu);
    if (changed) *changed = c;
    auto e = returned(*tu);
    check(e != nullptr, "no return found for: " + expr);
    return e;
}

enum class IT { Int, UInt, Long, ULong, LLong, ULLong };

static const char *itName(IT t) {
    switch (t) {
    case IT::Int: return "int";
    case IT::UInt: return "unsigned int";
    case IT::Long: return "long";
    case IT::ULong: return "unsigned long";
    case IT::LLong: return "long long";
    case IT::ULLong: return "unsigned long long";
    }
    return "?";
}

// EXPR folds to an integer literal of type `t` and value `v`, whose flags and
// suffix agree with that type.
static void foldsToInt(const std::string &expr, IT t, long long v) {
    auto e = fold(expr);
    if (!e) return;
    if (e->kind != Expr::Kind::Integer) {
        check(false, expr + ": not folded to an integer literal");
        return;
    }
    const auto &il = static_cast<const IntegerLiteral &>(*e);
    const bool uns = t == IT::UInt || t == IT::ULong || t == IT::ULLong;
    const bool lng = t == IT::Long || t == IT::ULong;
    const bool llng = t == IT::LLong || t == IT::ULLong;
    check(il.value == v, expr + ": value " + std::to_string(il.value) + ", want "
                             + std::to_string(v));
    check(il.isUnsigned == uns && il.isLong == lng && il.isLongLong == llng,
          expr + ": literal flags do not say " + itName(t));
    bool rawL = il.raw.find('L') != std::string::npos;
    check(rawL == (lng || llng), expr + ": raw '" + il.raw + "' suffix does not say " + itName(t));
}

// EXPR folds to a floating literal of type float (`isFloat`) or double with
// exactly the value `v`.
static void foldsToFloat(const std::string &expr, bool isFloat, double v) {
    auto e = fold(expr);
    if (!e) return;
    if (e->kind != Expr::Kind::Float) {
        check(false, expr + ": not folded to a floating literal");
        return;
    }
    const auto &fl = static_cast<const FloatLiteral &>(*e);
    check(fl.isFloat == isFloat, expr + ": wrong floating type");
    const bool same = (std::isnan(v) && std::isnan(fl.value)) || fl.value == v;
    check(same, expr + ": value " + std::to_string(fl.value) + ", want " + std::to_string(v));
}

// EXPR is left with kind `k` at the top.
static void staysAs(const std::string &expr, Expr::Kind k, const std::string &kindName) {
    auto e = fold(expr);
    if (!e) return;
    check(e->kind == k, expr + ": folded, want it left as a " + kindName);
}

static void folded() {
    // Integer arithmetic in the expression's own type.
    foldsToInt("2 + 3", IT::Int, 5);
    foldsToInt("(1 + 2) * 3", IT::Int, 9);
    foldsToInt("-5", IT::Int, -5);
    foldsToInt("~0u", IT::UInt, 0xFFFFFFFFll);
    foldsToInt("1L + 2", IT::Long, 3);
    foldsToInt("1LL + 2u", IT::LLong, 3);
    foldsToInt("1UL + 1LL", IT::ULLong, 2);
    foldsToInt("-7 / 2", IT::Int, -3);
    foldsToInt("-7 % 2", IT::Int, -1);
    foldsToInt("6 & 3 | 8 ^ 1", IT::Int, 11);
    foldsToInt("'a' + 1", IT::Int, 98);
    // Wraps, as the generated code does.
    foldsToInt("2147483647 + 1", IT::Int, -2147483647ll - 1);
    foldsToInt("4294967295u + 1", IT::UInt, 0);
    // A shift count is taken modulo the width.
    foldsToInt("1 << 33", IT::Int, 2);
    foldsToInt("-8 >> 1", IT::Int, -4);
    foldsToInt("0x80000000u >> 31", IT::UInt, 1);
    // Operands of different widths (#338): the left operand's type, and the
    // count taken modulo its width, negative or not.
    foldsToInt("4ull << 60", IT::ULLong, 0x4000000000000000ll);
    foldsToInt("(unsigned long long)4 << 60", IT::ULLong, 0x4000000000000000ll);
    foldsToInt("1 << 33L", IT::Int, 2);
    foldsToInt("1LL << -1", IT::LLong, INT64_MIN);
    foldsToInt("1 << -1LL", IT::Int, INT32_MIN);
    foldsToInt("-16LL >> 2u", IT::LLong, -4);
    foldsToInt("0x80000000u >> 31LL", IT::UInt, 1);
    // rem_s of the minimum by -1 gives 0 and does not trap.
    foldsToInt("(-2147483647 - 1) % -1", IT::Int, 0);
    // Comparisons and logical operators give int, after the usual conversions.
    foldsToInt("-1 < 1u", IT::Int, 0);
    foldsToInt("-1 < 1L", IT::Int, 1);
    foldsToInt("!0", IT::Int, 1);
    foldsToInt("2 && 0.0", IT::Int, 0);
    foldsToInt("0 || 0.5", IT::Int, 1);
    foldsToInt("1.5 > 1", IT::Int, 1);
    // Casts to int or wider.
    foldsToInt("(int)3.9", IT::Int, 3);
    foldsToInt("(int)-3.9", IT::Int, -3);
    foldsToInt("(unsigned)-0.5", IT::UInt, 0);
    foldsToInt("(long)-1", IT::Long, -1);
    foldsToInt("(unsigned)-1", IT::UInt, 0xFFFFFFFFll);
    foldsToInt("(int)4294967297L", IT::Int, 1);
    // Floating arithmetic in the expression's own type, rounded to nearest.
    foldsToFloat("1.5f + 2", true, 3.5);
    foldsToFloat("0.1f + 0.2f", true, (double)(0.1f + 0.2f));
    foldsToFloat("0.1 + 0.2", false, 0.1 + 0.2);
    foldsToFloat("-2.5", false, -2.5);
    foldsToFloat("(float)0.1", true, (double)0.1f);
    foldsToFloat("(double)16777217", false, 16777217.0);
    foldsToFloat("(float)16777217", true, 16777216.0);
    // Floating division by zero is folded, as it does not trap.
    foldsToFloat("1.0 / 0.0", false, INFINITY);
    foldsToFloat("0.0 / 0.0", false, NAN);
}

static void unfolded() {
    using K = Expr::Kind;
    // Trapping operations stay.
    staysAs("1 / 0", K::Binary, "division");
    staysAs("1 % 0", K::Binary, "remainder");
    staysAs("1L / 0L", K::Binary, "division");
    staysAs("(-2147483647 - 1) / -1", K::Binary, "division");
    staysAs("(int)1e10", K::Cast, "cast");
    staysAs("(int)-2147483649.0", K::Cast, "cast");
    staysAs("(unsigned)-1.0", K::Cast, "cast");
    staysAs("(int)(0.0 / 0.0)", K::Cast, "cast");
    // Casts to a type narrower than int stay, and so does what uses them.
    staysAs("(char)300", K::Cast, "cast");
    staysAs("(_Bool)2", K::Cast, "cast");
    staysAs("(unsigned char)1 > -1", K::Binary, "comparison");
    // Prefixed character constants are not operands.
    staysAs("u'a' > -1", K::Binary, "comparison");
    // Pointer casts and non-literal operands stay.
    staysAs("(int)(long)(char *)0", K::Cast, "cast");

    // A narrow cast keeps its cast around the folded operand.
    auto e = fold("(char)(1 + 2)");
    if (e && e->kind == K::Cast) {
        const auto &c = static_cast<const CastExpr &>(*e);
        check(c.expr && c.expr->kind == K::Integer
                  && static_cast<const IntegerLiteral &>(*c.expr).value == 3,
              "(char)(1 + 2): operand not folded to 3");
    } else {
        check(false, "(char)(1 + 2): the cast is gone");
    }
}

// Counts the binary operators left in the tree, by context.
struct CountBinary : opt::AstRewriter {
    int evaluated = 0, other = 0;
    void rewriteExpr(ExprPtr &slot, Context ctx) override {
        if (slot->kind != Expr::Kind::Binary) return;
        (ctx == Context::Evaluated ? evaluated : other) += 1;
    }
};

// Only run-time positions are folded: a static initializer, a case label, a
// sizeof operand and an array bound keep their expressions.
static void onlyEvaluated() {
    auto tu = parse(
        "static int g = 1 + 2;\n"
        "int a[1 + 2];\n"
        "int f(int x) {\n"
        "    switch (x) { case 1 + 2: return (int)sizeof(1 + 2); }\n"
        "    return 1 + 2;\n"
        "}\n");
    if (!tu) return;
    CountBinary before;
    before.walk(*tu);
    opt::ConstantFolding pass;
    check(pass.run(*tu), "nothing folded");
    CountBinary after;
    after.walk(*tu);
    check(before.evaluated == 1 && after.evaluated == 0,
          "run-time `1 + 2` not folded (" + std::to_string(before.evaluated) + " -> "
              + std::to_string(after.evaluated) + ")");
    check(before.other == 4 && after.other == 4,
          "a non-run-time `1 + 2` was folded (" + std::to_string(before.other) + " -> "
              + std::to_string(after.other) + ")");
}

// A second run over a folded tree changes nothing, so the pass manager's
// repeat-while-changed loop ends.
static void reachesFixedPoint() {
    auto tu = parse("int f(int x) { return (1 + 2) * x + (char)(3 * 4) + (1 / 0); }\n");
    if (!tu) return;
    opt::ConstantFolding pass;
    check(pass.run(*tu), "first run folded nothing");
    check(!pass.run(*tu), "second run reported a change");
}

int main() {
    folded();
    unfolded();
    onlyEvaluated();
    reachesFixedPoint();
    if (failures) return 1;
    std::cout << "constant_folding_test: OK\n";
    return 0;
}
