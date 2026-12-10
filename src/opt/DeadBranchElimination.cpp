#include "DeadBranchElimination.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include "AstQueries.hpp"
#include "AstRewriter.hpp"

namespace wvmcc::opt {

using namespace wvmcc::parser;

namespace {

using STS = DeclarationSpecifiers::SimpleTypeSpecifier;

// The truth value of a constant condition, or nothing if `e` is not one.
std::optional<bool> constantTruth(const ExprPtr &e) {
    if (!e) return std::nullopt;
    switch (e->kind) {
    case Expr::Kind::Integer:
        return static_cast<const IntegerLiteral &>(*e).value != 0;
    case Expr::Kind::Char: {
        const auto &c = static_cast<const CharLiteral &>(*e);
        return c.prefix ? c.wvalue != 0 : c.value != 0;
    }
    case Expr::Kind::Float:
        // -0.0 is false; a NaN compares unequal to 0, so it is true.
        return static_cast<const FloatLiteral &>(*e).value != 0.0;
    case Expr::Kind::String:
        // Decays to a pointer to the literal, which is never null.
        return true;
    default:
        return std::nullopt;
    }
}

// The arithmetic types, for typing the arms of a `?:`.
enum class Arith {
    Bool, Char, SChar, UChar, Short, UShort, Int, UInt, Long, ULong,
    LLong, ULLong, Float, Double, LDouble,
};

bool isFloating(Arith t) { return t == Arith::Float || t == Arith::Double || t == Arith::LDouble; }

bool isUnsigned(Arith t) {
    return t == Arith::Bool || t == Arith::UChar || t == Arith::UShort || t == Arith::UInt
        || t == Arith::ULong || t == Arith::ULLong;
}

// Integer conversion rank (6.3.1.1p1), for the types integer promotion leaves.
int rank(Arith t) {
    switch (t) {
    case Arith::Int: case Arith::UInt: return 0;
    case Arith::Long: case Arith::ULong: return 1;
    default: return 2;   // long long
    }
}

int width(Arith t) { return (t == Arith::Int || t == Arith::UInt) ? 32 : 64; }

Arith toUnsigned(Arith t) {
    switch (t) {
    case Arith::Int: return Arith::UInt;
    case Arith::Long: return Arith::ULong;
    case Arith::LLong: return Arith::ULLong;
    default: return t;
    }
}

// 6.3.1.1p2: every type narrower than int fits in int.
Arith promote(Arith t) {
    switch (t) {
    case Arith::Bool: case Arith::Char: case Arith::SChar: case Arith::UChar:
    case Arith::Short: case Arith::UShort:
        return Arith::Int;
    default:
        return t;
    }
}

// 6.3.1.8: the usual arithmetic conversions.
Arith commonType(Arith a, Arith b) {
    if (a == Arith::LDouble || b == Arith::LDouble) return Arith::LDouble;
    if (a == Arith::Double || b == Arith::Double) return Arith::Double;
    if (a == Arith::Float || b == Arith::Float) return Arith::Float;
    a = promote(a);
    b = promote(b);
    if (a == b) return a;
    if (isUnsigned(a) == isUnsigned(b)) return rank(a) >= rank(b) ? a : b;
    Arith u = isUnsigned(a) ? a : b;
    Arith s = isUnsigned(a) ? b : a;
    if (rank(u) >= rank(s)) return u;
    if (width(s) > width(u)) return s;
    return toUnsigned(s);
}

// The type a list of type-specifier keywords names, if arithmetic.
std::optional<Arith> arithFromSpecs(const std::vector<STS> &specs) {
    int chars = 0, shorts = 0, ints = 0, longs = 0, floats = 0, doubles = 0;
    int signeds = 0, unsigneds = 0, bools = 0;
    for (STS s : specs) {
        switch (s) {
        case STS::Char: ++chars; break;
        case STS::Short: ++shorts; break;
        case STS::Int: ++ints; break;
        case STS::Long: ++longs; break;
        case STS::Float: ++floats; break;
        case STS::Double: ++doubles; break;
        case STS::Signed: ++signeds; break;
        case STS::Unsigned: ++unsigneds; break;
        case STS::Bool: ++bools; break;
        default: return std::nullopt;   // void, _Complex, _Imaginary, none
        }
    }
    if (specs.empty()) return std::nullopt;
    if (bools) return Arith::Bool;
    if (floats) return Arith::Float;
    if (doubles) return longs ? Arith::LDouble : Arith::Double;
    if (chars) return unsigneds ? Arith::UChar : signeds ? Arith::SChar : Arith::Char;
    if (shorts) return unsigneds ? Arith::UShort : Arith::Short;
    if (longs >= 2) return unsigneds ? Arith::ULLong : Arith::LLong;
    if (longs == 1) return unsigneds ? Arith::ULong : Arith::Long;
    return unsigneds ? Arith::UInt : Arith::Int;
}

std::vector<STS> specsOf(Arith t) {
    switch (t) {
    case Arith::Bool: return {STS::Bool};
    case Arith::Char: return {STS::Char};
    case Arith::SChar: return {STS::Signed, STS::Char};
    case Arith::UChar: return {STS::Unsigned, STS::Char};
    case Arith::Short: return {STS::Short};
    case Arith::UShort: return {STS::Unsigned, STS::Short};
    case Arith::Int: return {STS::Int};
    case Arith::UInt: return {STS::Unsigned, STS::Int};
    case Arith::Long: return {STS::Long};
    case Arith::ULong: return {STS::Unsigned, STS::Long};
    case Arith::LLong: return {STS::Long, STS::Long};
    case Arith::ULLong: return {STS::Unsigned, STS::Long, STS::Long};
    case Arith::Float: return {STS::Float};
    case Arith::Double: return {STS::Double};
    case Arith::LDouble: return {STS::Long, STS::Double};
    }
    return {STS::Int};
}

// The arithmetic type of `e` when it is known without local-variable types:
// literals, casts to a type spelled with keywords, sizeof / _Alignof, and
// operators over these. Literal types follow codegen
// (FunctionCodegen::getExprTypeNode), so a cast never changes what the
// generated code already took the literal to be.
std::optional<Arith> knownType(const ExprPtr &e) {
    if (!e) return std::nullopt;
    switch (e->kind) {
    case Expr::Kind::Integer: {
        const auto &il = static_cast<const IntegerLiteral &>(*e);
        bool isLong = il.isUnsigned
            ? (std::uint64_t)il.value > 0xFFFFFFFFULL
            : (il.value > std::numeric_limits<std::int32_t>::max()
               || il.value < std::numeric_limits<std::int32_t>::min());
        for (char c : il.raw)
            if (c == 'l' || c == 'L') { isLong = true; break; }
        if (il.isUnsigned) return isLong ? Arith::ULong : Arith::UInt;
        return isLong ? Arith::Long : Arith::Int;
    }
    case Expr::Kind::Char: {
        const auto &c = static_cast<const CharLiteral &>(*e);
        if (!c.prefix) return Arith::Int;
        return arithFromSpecs(literalElementSpecs(c.prefix));
    }
    case Expr::Kind::Float:
        return static_cast<const FloatLiteral &>(*e).isFloat ? Arith::Float : Arith::Double;
    case Expr::Kind::Sizeof:
    case Expr::Kind::AlignOf:
        return Arith::ULong;   // size_t
    case Expr::Kind::Cast: {
        TypeNodePtr t = static_cast<const CastExpr &>(*e).type;
        while (t && t->kind == TypeNode::Kind::Qualified) t = t->pointee;
        // A typedef-name or other spelling is kept in `text`; it is not
        // resolvable here.
        if (!t || t->kind != TypeNode::Kind::Builtin || !t->text.empty()) return std::nullopt;
        return arithFromSpecs(t->simple);
    }
    case Expr::Kind::Unary: {
        const auto &u = static_cast<const UnaryExpr &>(*e);
        auto r = knownType(u.rhs);
        if (!r) return std::nullopt;
        if (u.op == "!") return Arith::Int;
        if (u.op == "+" || u.op == "-" || u.op == "~") return promote(*r);
        return std::nullopt;
    }
    case Expr::Kind::Binary: {
        const auto &b = static_cast<const BinaryExpr &>(*e);
        auto l = knownType(b.lhs);
        auto r = knownType(b.rhs);
        if (!l || !r) return std::nullopt;
        const std::string &op = b.op;
        if (op == ",") return r;
        if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">="
            || op == "&&" || op == "||")
            return Arith::Int;
        if (op == "<<" || op == ">>") return promote(*l);
        if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%"
            || op == "&" || op == "|" || op == "^")
            return commonType(*l, *r);
        return std::nullopt;   // assignments
    }
    case Expr::Kind::Ternary: {
        const auto &t = static_cast<const TernaryExpr &>(*e);
        if (!knownType(t.cond)) return std::nullopt;
        auto a = knownType(t.thenExpr);
        auto b = knownType(t.elseExpr);
        if (!a || !b) return std::nullopt;
        return commonType(*a, *b);
    }
    default:
        return std::nullopt;
    }
}

ExprPtr intLiteral(int v, const SourceSpan &span) {
    auto lit = make_ast_with_span<IntegerLiteral>(span);
    lit->kind = Expr::Kind::Integer;
    lit->value = v;
    lit->raw = std::to_string(v);
    return lit;
}

// `x != 0`, of type int.
ExprPtr notEqualZero(const ExprPtr &x, const SourceSpan &span) {
    auto ne = make_ast_with_span<BinaryExpr>(span);
    ne->kind = Expr::Kind::Binary;
    ne->op = "!=";
    ne->lhs = x;
    ne->rhs = intLiteral(0, span);
    ne->opSpan = span;
    return ne;
}

StmtPtr emptyStmt(const SourceSpan &span) {
    auto s = make_ast_with_span<Stmt>(span);
    s->kind = Stmt::Kind::Empty;
    return s;
}

class Rewriter : public AstRewriter {
public:
    bool changed = false;

protected:
    void rewriteExpr(ExprPtr &slot, Context ctx) override {
        if (!slot || ctx != Context::Evaluated) return;
        if (slot->kind == Expr::Kind::Binary) {
            auto &b = static_cast<BinaryExpr &>(*slot);
            if (b.op != "&&" && b.op != "||") return;
            auto truth = constantTruth(b.lhs);
            if (!truth) return;
            const bool isAnd = b.op == "&&";
            if (*truth != isAnd)
                slot = intLiteral(isAnd ? 0 : 1, slot->span);   // 0 && x, 1 || x
            else
                slot = notEqualZero(b.rhs, slot->span);          // 1 && x, 0 || x
            changed = true;
        } else if (slot->kind == Expr::Kind::Ternary) {
            auto &t = static_cast<TernaryExpr &>(*slot);
            auto truth = constantTruth(t.cond);
            if (!truth) return;
            auto a = knownType(t.thenExpr);
            auto b = knownType(t.elseExpr);
            if (!a || !b) return;
            ExprPtr chosen = *truth ? t.thenExpr : t.elseExpr;
            if (*a != *b) {
                auto tn = make_ast_with_span<TypeNode>(slot->span);
                tn->kind = TypeNode::Kind::Builtin;
                tn->simple = specsOf(commonType(*a, *b));
                auto cast = make_ast_with_span<CastExpr>(slot->span);
                cast->kind = Expr::Kind::Cast;
                cast->type = tn;
                cast->expr = chosen;
                chosen = cast;
            }
            slot = chosen;
            changed = true;
        }
    }

    void rewriteStmt(StmtPtr &slot) override {
        if (!slot) return;
        switch (slot->kind) {
        case Stmt::Kind::If: {
            auto &i = static_cast<IfStmt &>(*slot);
            auto truth = constantTruth(i.cond);
            if (!truth) return;
            if (*truth) {
                if (i.elseStmt && hasInteriorEntry(*i.elseStmt)) return;
                slot = i.thenStmt;
            } else {
                if (hasInteriorEntry(i.thenStmt)) return;
                slot = i.elseStmt ? *i.elseStmt : emptyStmt(slot->span);
            }
            changed = true;
            return;
        }
        case Stmt::Kind::While: {
            auto &w = static_cast<WhileStmt &>(*slot);
            auto truth = constantTruth(w.cond);
            if (!truth || *truth || hasInteriorEntry(w.body)) return;
            slot = emptyStmt(slot->span);
            changed = true;
            return;
        }
        case Stmt::Kind::For: {
            auto &f = static_cast<ForStmt &>(*slot);
            if (!f.cond) return;
            auto truth = constantTruth(*f.cond);
            if (!truth || *truth || hasInteriorEntry(f.body)) return;
            const SourceSpan span = slot->span;
            if (f.init.empty()) {
                slot = emptyStmt(span);
            } else if (f.init.size() == 1 && std::holds_alternative<StmtPtr>(f.init[0]->item)) {
                slot = std::get<StmtPtr>(f.init[0]->item);
            } else {
                // Declarations: a block keeps them in a scope of their own.
                auto block = make_ast_with_span<CompoundStmt>(span);
                block->kind = Stmt::Kind::Compound;
                block->items = f.init;
                slot = block;
            }
            changed = true;
            return;
        }
        default:
            return;
        }
    }
};

} // namespace

bool DeadBranchElimination::run(TranslationUnit &tu) {
    Rewriter r;
    r.walk(tu);
    return r.changed;
}

} // namespace wvmcc::opt
