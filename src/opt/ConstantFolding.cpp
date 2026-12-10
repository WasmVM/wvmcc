#include "ConstantFolding.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include "AstRewriter.hpp"

namespace wvmcc::opt {

using namespace wvmcc::parser;

namespace {

// The arithmetic types a folded value can have. A type narrower than int is
// never one: a literal cannot express it, and integer promotion takes every
// operand to int or wider. long double is double in wvmcc.
enum class T { Int, UInt, Long, ULong, LLong, ULLong, Float, Double, LongDouble };

bool isFloating(T t) { return t == T::Float || t == T::Double || t == T::LongDouble; }
bool isUnsigned(T t) { return t == T::UInt || t == T::ULong || t == T::ULLong; }
int widthOf(T t) { return (t == T::Int || t == T::UInt || t == T::Float) ? 32 : 64; }
int rankOf(T t) {
    switch (t) {
    case T::Int: case T::UInt: return 1;
    case T::Long: case T::ULong: return 2;
    default: return 3;
    }
}
T toUnsigned(T t) {
    switch (t) {
    case T::Int: return T::UInt;
    case T::Long: return T::ULong;
    case T::LLong: return T::ULLong;
    default: return t;
    }
}

// An integer is kept as its bit pattern in the low widthOf() bits of `bits`
// (the upper bits zero); a floating value in `d`, which for float holds a
// value float can represent.
struct Value {
    T type;
    std::uint64_t bits = 0;
    double d = 0;

    std::uint64_t u() const { return bits; }
    std::int64_t s() const {
        if (widthOf(type) == 32) return (std::int64_t)(std::int32_t)(std::uint32_t)bits;
        return (std::int64_t)bits;
    }
    bool truth() const { return isFloating(type) ? d != 0 : bits != 0; }
};

Value makeInt(T t, std::uint64_t bits) {
    Value v{t};
    v.bits = widthOf(t) == 32 ? (bits & 0xFFFFFFFFull) : bits;
    return v;
}

Value makeFloat(T t, double d) {
    Value v{t};
    v.d = t == T::Float ? (double)(float)d : d;
    return v;
}

bool rawHasL(const std::string &raw) {
    for (char c : raw)
        if (c == 'l' || c == 'L') return true;
    return false;
}

// The value of a literal operand. Only unprefixed character constants: a
// u/U/L constant has a type codegen treats as unsigned or narrow, unlike C.
std::optional<Value> literalValue(const Expr &e) {
    switch (e.kind) {
    case Expr::Kind::Integer: {
        const auto &il = static_cast<const IntegerLiteral &>(e);
        // The width as FunctionCodegen::emitIntegerLiteral picks it.
        const bool fits32 = il.isUnsigned
            ? (std::uint64_t)il.value <= 0xFFFFFFFFull
            : (il.value >= INT32_MIN && il.value <= INT32_MAX);
        const bool wide = il.isLong || il.isLongLong || rawHasL(il.raw) || !fits32;
        T t;
        if (!wide) t = T::Int;
        else if (il.isLongLong) t = T::LLong;
        else t = T::Long;
        if (il.isUnsigned) t = toUnsigned(t);
        return makeInt(t, (std::uint64_t)il.value);
    }
    case Expr::Kind::Float: {
        const auto &fl = static_cast<const FloatLiteral &>(e);
        if (fl.isFloat) return makeFloat(T::Float, fl.value);
        return makeFloat(rawHasL(fl.raw) ? T::LongDouble : T::Double, fl.value);
    }
    case Expr::Kind::Char: {
        const auto &cl = static_cast<const CharLiteral &>(e);
        if (cl.prefix) return std::nullopt;
        return makeInt(T::Int, (std::uint64_t)(std::int64_t)cl.value);
    }
    default:
        return std::nullopt;
    }
}

// The conversion of `v` to `to` (6.3.1.3, 6.3.1.4, 6.3.1.5), or nothing for a
// floating value that `to`'s range does not hold.
std::optional<Value> convert(const Value &v, T to) {
    if (!isFloating(to)) {
        if (!isFloating(v.type))
            return makeInt(to, isUnsigned(v.type) ? v.u() : (std::uint64_t)v.s());
        if (std::isnan(v.d)) return std::nullopt;
        const double t = std::trunc(v.d);
        const int w = widthOf(to);
        if (isUnsigned(to)) {
            if (!(t >= 0 && t < std::ldexp(1.0, w))) return std::nullopt;
            return makeInt(to, (std::uint64_t)t);
        }
        if (!(t >= -std::ldexp(1.0, w - 1) && t < std::ldexp(1.0, w - 1))) return std::nullopt;
        return makeInt(to, (std::uint64_t)(std::int64_t)t);
    }
    if (isFloating(v.type)) return makeFloat(to, v.d);
    // Integer to floating, rounded once to nearest in the target type, as
    // the wasm convert instructions do.
    if (to == T::Float)
        return makeFloat(to, isUnsigned(v.type) ? (double)(float)v.u() : (double)(float)v.s());
    return makeFloat(to, isUnsigned(v.type) ? (double)v.u() : (double)v.s());
}

// The usual arithmetic conversions (6.3.1.8) of two promoted types.
T commonType(T a, T b) {
    if (a == T::LongDouble || b == T::LongDouble) return T::LongDouble;
    if (a == T::Double || b == T::Double) return T::Double;
    if (a == T::Float || b == T::Float) return T::Float;
    if (isUnsigned(a) == isUnsigned(b)) return rankOf(a) >= rankOf(b) ? a : b;
    const T u = isUnsigned(a) ? a : b;
    const T s = isUnsigned(a) ? b : a;
    if (rankOf(u) >= rankOf(s)) return u;
    if (widthOf(s) > widthOf(u)) return s;
    return toUnsigned(s);
}

Value makeBool(bool b) { return makeInt(T::Int, b ? 1 : 0); }

std::optional<Value> foldUnary(const std::string &op, const Value &v) {
    if (op == "!") return makeBool(!v.truth());
    if (op == "+") return v;
    if (op == "-") {
        if (isFloating(v.type)) return makeFloat(v.type, -v.d);
        return makeInt(v.type, 0 - v.u());
    }
    if (op == "~") {
        if (isFloating(v.type)) return std::nullopt;
        return makeInt(v.type, ~v.u());
    }
    return std::nullopt;
}

template <typename F>
std::optional<Value> floatingArith(const std::string &op, T t, F x, F y) {
    if (op == "+") return makeFloat(t, (double)(F)(x + y));
    if (op == "-") return makeFloat(t, (double)(F)(x - y));
    if (op == "*") return makeFloat(t, (double)(F)(x * y));
    if (op == "/") return makeFloat(t, (double)(F)(x / y));
    if (op == "==") return makeBool(x == y);
    if (op == "!=") return makeBool(x != y);
    if (op == "<") return makeBool(x < y);
    if (op == ">") return makeBool(x > y);
    if (op == "<=") return makeBool(x <= y);
    if (op == ">=") return makeBool(x >= y);
    return std::nullopt;
}

std::optional<Value> foldBinary(const std::string &op, const Value &l, const Value &r) {
    if (op == "&&") return makeBool(l.truth() && r.truth());
    if (op == "||") return makeBool(l.truth() || r.truth());

    if (op == "<<" || op == ">>") {
        // 6.5.7: the result has the left operand's type; no usual arithmetic
        // conversions. Codegen converts the count to the left operand's
        // width (extend or wrap) and the shift instruction takes it modulo
        // that width (#338); neither conversion changes the low bits used,
        // so the count's own width does not matter here.
        if (isFloating(l.type) || isFloating(r.type)) return std::nullopt;
        const int w = widthOf(l.type);
        const unsigned c = (unsigned)(r.u() & (std::uint64_t)(w - 1));
        if (op == "<<") return makeInt(l.type, l.u() << c);
        if (isUnsigned(l.type)) return makeInt(l.type, l.u() >> c);
        return makeInt(l.type, (std::uint64_t)(l.s() >> c));
    }

    const T c = commonType(l.type, r.type);
    auto lc = convert(l, c), rc = convert(r, c);
    if (!lc || !rc) return std::nullopt;
    const Value &a = *lc, &b = *rc;

    if (c == T::Float) return floatingArith<float>(op, c, (float)a.d, (float)b.d);
    if (isFloating(c)) return floatingArith<double>(op, c, a.d, b.d);

    const bool uns = isUnsigned(c);
    const int w = widthOf(c);
    const std::int64_t minS = w == 32 ? (std::int64_t)INT32_MIN : INT64_MIN;
    if (op == "+") return makeInt(c, a.u() + b.u());
    if (op == "-") return makeInt(c, a.u() - b.u());
    if (op == "*") return makeInt(c, a.u() * b.u());
    if (op == "&") return makeInt(c, a.u() & b.u());
    if (op == "|") return makeInt(c, a.u() | b.u());
    if (op == "^") return makeInt(c, a.u() ^ b.u());
    if (op == "/" || op == "%") {
        if (b.u() == 0) return std::nullopt;             // traps
        if (uns) return makeInt(c, op == "/" ? a.u() / b.u() : a.u() % b.u());
        if (a.s() == minS && b.s() == -1) {
            if (op == "/") return std::nullopt;           // traps
            return makeInt(c, 0);                         // rem_s gives 0
        }
        return makeInt(c, (std::uint64_t)(op == "/" ? a.s() / b.s() : a.s() % b.s()));
    }
    if (op == "==") return makeBool(a.u() == b.u());
    if (op == "!=") return makeBool(a.u() != b.u());
    if (op == "<") return makeBool(uns ? a.u() < b.u() : a.s() < b.s());
    if (op == ">") return makeBool(uns ? a.u() > b.u() : a.s() > b.s());
    if (op == "<=") return makeBool(uns ? a.u() <= b.u() : a.s() <= b.s());
    if (op == ">=") return makeBool(uns ? a.u() >= b.u() : a.s() >= b.s());
    return std::nullopt;
}

// The type a cast names, when it is an arithmetic type at least as wide as
// int written with type-specifier keywords (a typedef of one is resolved to
// them by the parser).
std::optional<T> castTarget(const CastExpr &c) {
    if (!c.type || c.type->kind != TypeNode::Kind::Builtin || !c.type->text.empty())
        return std::nullopt;
    if (c.typeName && (!c.typeName->leadingPointers.empty() || c.typeName->absDecl))
        return std::nullopt;
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    int longs = 0;
    bool uns = false, flt = false, dbl = false, other = false;
    for (S s : c.type->simple) {
        switch (s) {
        case S::Long: ++longs; break;
        case S::Unsigned: uns = true; break;
        case S::Int: case S::Signed: break;
        case S::Float: flt = true; break;
        case S::Double: dbl = true; break;
        default: other = true; break;   // char, short, _Bool, void, complex
        }
    }
    if (other || c.type->simple.empty()) return std::nullopt;
    if (flt) return (longs || dbl || uns) ? std::nullopt : std::optional<T>(T::Float);
    if (dbl) return (uns || longs > 1) ? std::nullopt
                                       : std::optional<T>(longs ? T::LongDouble : T::Double);
    if (longs == 0) return uns ? T::UInt : T::Int;
    if (longs == 1) return uns ? T::ULong : T::Long;
    if (longs == 2) return uns ? T::ULLong : T::LLong;
    return std::nullopt;
}

ExprPtr makeLiteral(const Value &v, const Expr &replaced) {
    ExprPtr out;
    if (isFloating(v.type)) {
        auto fl = make_ast<FloatLiteral>();
        fl->kind = Expr::Kind::Float;
        fl->value = v.d;
        fl->isFloat = v.type == T::Float;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%a", v.d);
        fl->raw = buf;
        if (v.type == T::Float) fl->raw += "f";
        if (v.type == T::LongDouble) fl->raw += "L";
        out = fl;
    } else {
        auto il = make_ast<IntegerLiteral>();
        il->kind = Expr::Kind::Integer;
        il->isUnsigned = isUnsigned(v.type);
        il->isLong = v.type == T::Long || v.type == T::ULong;
        il->isLongLong = v.type == T::LLong || v.type == T::ULLong;
        il->value = il->isUnsigned ? (std::int64_t)v.u() : v.s();
        il->raw = il->isUnsigned ? std::to_string(v.u()) : std::to_string(v.s());
        if (il->isUnsigned) il->raw += "u";
        if (il->isLong) il->raw += "L";
        if (il->isLongLong) il->raw += "LL";
        out = il;
    }
    out->span = replaced.span;
    out->parenSpan = replaced.parenSpan;
    return out;
}

class Folder : public AstRewriter {
public:
    bool changed = false;

protected:
    void rewriteExpr(ExprPtr &slot, Context ctx) override {
        if (ctx != Context::Evaluated) return;
        std::optional<Value> v;
        switch (slot->kind) {
        case Expr::Kind::Unary: {
            const auto &u = static_cast<const UnaryExpr &>(*slot);
            if (!u.rhs) return;
            auto x = literalValue(*u.rhs);
            if (x) v = foldUnary(u.op, *x);
            break;
        }
        case Expr::Kind::Binary: {
            const auto &b = static_cast<const BinaryExpr &>(*slot);
            if (!b.lhs || !b.rhs) return;
            auto l = literalValue(*b.lhs), r = literalValue(*b.rhs);
            if (l && r) v = foldBinary(b.op, *l, *r);
            break;
        }
        case Expr::Kind::Cast: {
            const auto &c = static_cast<const CastExpr &>(*slot);
            if (!c.expr) return;
            auto x = literalValue(*c.expr);
            auto to = castTarget(c);
            if (x && to) v = convert(*x, *to);
            break;
        }
        default:
            return;
        }
        if (!v) return;
        slot = makeLiteral(*v, *slot);
        changed = true;
    }
};

} // namespace

bool ConstantFolding::run(TranslationUnit &tu) {
    Folder f;
    f.walk(tu);
    return f.changed;
}

} // namespace wvmcc::opt
