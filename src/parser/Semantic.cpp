#include "Semantic.hpp"

#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <string>
#include <algorithm>
#include "ConstExprEval.hpp"

using wvmcc::Diagnostic;


namespace wvmcc::parser {
// Try to parse an alignment expression string to a numeric value.
// Supports simple integer literals (decimal) and returns std::nullopt for others.
static std::optional<long long> parseAlignmentValue(const std::string &s) {
    // trim
    size_t a = 0; while (a < s.size() && isspace((unsigned char)s[a])) a++;
    size_t b = s.size(); while (b > a && isspace((unsigned char)s[b-1])) b--;
    if (b <= a) return std::nullopt;
    std::string t = s.substr(a, b - a);
    // If it's a simple decimal integer literal
    bool allDigits = true;
    for (char c : t) { if (!isdigit((unsigned char)c)) { allDigits = false; break; } }
    if (allDigits) {
        try {
            long long v = std::stoll(t);
            return v;
        } catch (...) { return std::nullopt; }
    }
    // Could add support for more forms (_Alignof(...)) in future
    // Support simple _Alignof(type-name) forms by mapping common builtins
    // to target alignment values (assume typical LP64 layout: char=1, short=2,
    // int=4, long=8, long long=8, float=4, double=8, pointer=8).
    // Accept forms like "_Alignof(int)" or "_Alignof( unsigned long )".
    auto starts_with = [&](const std::string &p) {
        if (t.size() < p.size()) return false;
        return t.compare(0, p.size(), p) == 0;
    };
    // find _Alignof(...)
    const std::string key = "_Alignof";
    size_t pos = std::string::npos;
    for (size_t i = 0; i + key.size() <= t.size(); ++i) {
        if (t.compare(i, key.size(), key) == 0) { pos = i; break; }
    }
    if (pos != std::string::npos) {
        // find '(' after key
        size_t p = t.find('(', pos + key.size());
        if (p == std::string::npos) return std::nullopt;
        size_t q = t.find(')', p+1);
        if (q == std::string::npos) return std::nullopt;
        std::string inner = t.substr(p+1, q - (p+1));
        // trim inner
        size_t ia = 0; while (ia < inner.size() && isspace((unsigned char)inner[ia])) ia++;
        size_t ib = inner.size(); while (ib > ia && isspace((unsigned char)inner[ib-1])) ib--;
        if (ib <= ia) return std::nullopt;
        std::string typ = inner.substr(ia, ib-ia);
        // normalize multiple spaces to single and lower-case
        std::string norm;
        bool lastSpace = false;
        for (char c : typ) {
            if (isspace((unsigned char)c)) {
                if (!lastSpace) { norm.push_back(' '); lastSpace = true; }
            } else { norm.push_back((char)tolower((unsigned char)c)); lastSpace = false; }
        }
        // simple mapping for common type-names
        static const std::unordered_map<std::string,long long> alignMap = {
            {"char",1}, {"signed char",1}, {"unsigned char",1},
            {"short",2}, {"short int",2}, {"signed short",2}, {"signed short int",2}, {"unsigned short",2}, {"unsigned short int",2},
            {"int",4}, {"signed",4}, {"signed int",4}, {"unsigned",4}, {"unsigned int",4},
            {"long",8}, {"long int",8}, {"signed long",8}, {"signed long int",8}, {"unsigned long",8}, {"unsigned long int",8},
            {"long long",8}, {"long long int",8}, {"unsigned long long",8}, {"unsigned long long int",8},
            {"float",4}, {"double",8}, {"long double",16}, {"_bool",1},
            {"void *",8}, {"char *",8}
        };
        // If the normalized type is a pointer-like form ending with '*', treat as pointer
        if (!norm.empty() && norm.back() == '*') return 8;
        auto it = alignMap.find(norm);
        if (it != alignMap.end()) return it->second;
        return std::nullopt;
    }
    return std::nullopt;
}

// Compute effective alignment value from a vector of align-spec strings.
// Returns optional numeric value (max of numeric entries) and also returns
// a canonical concatenated text for fallback comparisons.
static std::pair<std::optional<long long>, std::string> computeAlignFromSpecs(const std::vector<std::string> &specs) {
    std::optional<long long> maxv;
    std::string canon;
    for (const auto &a : specs) {
        if (!canon.empty()) canon += ";";
        // trim each element
        size_t i = 0; while (i < a.size() && isspace((unsigned char)a[i])) i++;
        size_t j = a.size(); while (j > i && isspace((unsigned char)a[j-1])) j--;
        std::string t = a.substr(i, j - i);
        canon += t;
        auto val = parseAlignmentValue(t);
        if (val.has_value()) {
            if (!maxv.has_value() || *val > *maxv) maxv = val;
        }
    }
    return {maxv, canon};
}

// forward declarations for helper functions defined later in this file
static std::string declaratorName(const DeclaratorPtr &d);
static bool declarationObjectIsConst(const DeclarationPtr &d);
static bool specsDeclObjectIsConst(const DeclarationSpecifiers &specs, const DeclaratorPtr &declarator);


// Member-level implementation that can resolve _Alignof(type-name) via the
// translation unit when possible. It delegates to the static computeAlignFromSpecs
// for basic canonicalization, but attempts to evaluate _Alignof(...) expressions
// that name structs/unions/typedefs by walking the TU.
std::pair<std::optional<long long>, std::string> Semantic::computeAlignFromSpecsTU(const DeclarationSpecifiers &specs) const {
    std::optional<long long> maxv;
    std::string canon;
    auto trim = [](const std::string &s) {
        size_t a = 0; while (a < s.size() && isspace((unsigned char)s[a])) a++;
        size_t b = s.size(); while (b > a && isspace((unsigned char)s[b-1])) b--;
        return s.substr(a, b - a);
    };
    // helper to compute struct/union alignment from its specifier (recursive)
    std::function<long long(const std::shared_ptr<StructOrUnionSpecifier>&)> computeAlignForSU;
    computeAlignForSU = [&](const std::shared_ptr<StructOrUnionSpecifier> &su)->long long {
        long long amax = 1;
        if (!su) return amax;
        for (const auto &m : su->members) {
            if (m.declarators.empty()) {
                // anonymous nested specifiers: try nested structs/unions
                for (const auto &nts : m.specifiers.typeSpecifiers) {
                    if (nts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && nts.su && nts.su->hasBody) {
                        long long sub = computeAlignForSU(nts.su);
                        if (sub > amax) amax = sub;
                    }
                }
                continue;
            }
            for (const auto &sd : m.declarators) {
                bool isPtr = false;
                if (sd.declarator) {
                    DeclaratorPtr cur = sd.declarator;
                    while (cur) {
                        if (cur->kind == Declarator::Kind::Pointer) { isPtr = true; break; }
                        if (cur->inner.has_value()) cur = cur->inner.value(); else break;
                    }
                }
                if (isPtr) { if (8 > amax) amax = 8; continue; }
                // look at the specifiers for a simple mapping
                for (const auto &mts : m.specifiers.typeSpecifiers) {
                    if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) {
                        for (auto st : mts.simple) {
                            long long v = 4;
                            using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                            if (st == S::Char) v = 1;
                            else if (st == S::Short) v = 2;
                            else if (st == S::Int) v = 4;
                            else if (st == S::Long) v = 8;
                            else if (st == S::Float) v = 4;
                            else if (st == S::Double) v = 8;
                            if (v > amax) amax = v;
                        }
                    } else if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && mts.su && mts.su->hasBody) {
                        long long sub = computeAlignForSU(mts.su);
                        if (sub > amax) amax = sub;
                    }
                }
            }
        }
        return amax;
    };

    // First, try parsed expression forms from _Alignas(...)
    for (const auto &e : specs.alignExprs) {
        if (!canon.empty()) canon += ";";
        if (!e) {
            canon += "<expr>";
            continue;
        }
        // try constant-eval
        auto v = ConstExprEvaluator::evalIntegerConstantExpr(e);
        if (v.has_value()) {
            if (!maxv.has_value() || *v > *maxv) maxv = v;
            // canonical text for integer literals
            if (e->kind == Expr::Kind::Integer) {
                auto il = std::dynamic_pointer_cast<IntegerLiteral>(e);
                canon += il ? il->raw : "<int>";
            } else {
                canon += "<const-expr>";
            }
            continue;
        }
        // if it's an AlignOfExpr with recorded typeText, attempt TU resolution
        if (e->kind == Expr::Kind::AlignOf) {
            auto ae = std::dynamic_pointer_cast<AlignOfExpr>(e);
            if (ae) {
                std::string norm;
                // normalize typeText to lower-case and single spaces
                bool lastSpace = false;
                for (char c : ae->typeText) {
                    if (isspace((unsigned char)c)) { if (!lastSpace) { norm.push_back(' '); lastSpace = true; } }
                    else { norm.push_back((char)tolower((unsigned char)c)); lastSpace = false; }
                }
                canon += std::string("_Alignof(") + ae->typeText + ")";
                // struct/union name
                if (norm.rfind("struct ", 0) == 0 || norm.rfind("union ", 0) == 0) {
                    std::string tag = norm.substr(norm.find(' ')+1);
                    if (tu_) {
                        for (const auto &ext : tu_->externals) {
                            if (!ext) continue;
                            if (auto decl = std::get_if<DeclarationPtr>(&ext->decl)) {
                                if (!*decl) continue;
                                for (const auto &ts : (*decl)->specifiers.typeSpecifiers) {
                                    if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su && ts.su->hasBody && ts.su->name && *ts.su->name == tag) {
                                        long long a = computeAlignForSU(ts.su);
                                        if (!maxv.has_value() || a > *maxv) maxv = a;
                                        goto next_expr;
                                    }
                                }
                            }
                        }
                    }
                } else {
                    // typedef resolution via TU
                    if (tu_) {
                        for (const auto &ext : tu_->externals) {
                            if (!ext) continue;
                            if (auto decl = std::get_if<DeclarationPtr>(&ext->decl)) {
                                if (!*decl) continue;
                                if ((*decl)->specifiers.hasStorage(StorageClass::Typedef) && (*decl)->declarator) {
                                    std::string dn = declaratorName((*decl)->declarator);
                                    if (dn == norm) {
                                        for (const auto &ts : (*decl)->specifiers.typeSpecifiers) {
                                            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su && ts.su->hasBody) {
                                                long long a = computeAlignForSU(ts.su);
                                                if (!maxv.has_value() || a > *maxv) maxv = a;
                                                goto next_expr;
                                            }
                                            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) {
                                                long long a = 4;
                                                for (auto st : ts.simple) {
                                                    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                                                    if (st == S::Char) a = std::max(a, 1LL);
                                                    else if (st == S::Short) a = std::max(a, 2LL);
                                                    else if (st == S::Int) a = std::max(a, 4LL);
                                                    else if (st == S::Long) a = std::max(a, 8LL);
                                                    else if (st == S::Float) a = std::max(a, 4LL);
                                                    else if (st == S::Double) a = std::max(a, 8LL);
                                                }
                                                if (!maxv.has_value() || a > *maxv) maxv = a;
                                                goto next_expr;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        // fallback canonical text for unknown expr
        canon += "<expr>";
        next_expr: ;
    }

    // Then process any legacy textual alignSpec strings
    if (!specs.alignSpec.empty()) {
        auto [val, c] = computeAlignFromSpecs(specs.alignSpec);
        if (!canon.empty() && !c.empty()) canon += ";";
        canon += c;
        if (val.has_value()) {
            if (!maxv.has_value() || *val > *maxv) maxv = val;
        }
    }
    return {maxv, canon};
}

bool Semantic::genericAssocMatches(const std::shared_ptr<TypeNode> &assoc, const std::shared_ptr<TypeNode> &ctrl) {
    auto cv = [](TypeQualifier q) {
        return (hasTypeQual(q, TypeQualifier::Const) ? 1 : 0) | (hasTypeQual(q, TypeQualifier::Volatile) ? 2 : 0);
    };
    auto topQual = [&](const std::shared_ptr<TypeNode> &t) {
        return t->kind == TypeNode::Kind::Pointer ? t->ptrQual != TypeQualifier::None : cv(t->qual) != 0;
    };
    auto a = assoc;
    auto c = ctrl;
    while (c && c->kind == TypeNode::Kind::Qualified && c->pointee) c = c->pointee;
    if (!a || !c) return false;
    // A qualified type is not compatible with the unqualified controlling one.
    if (topQual(a)) return false;
    if (topQual(c)) {
        auto u = std::make_shared<TypeNode>(*c);
        u->ptrQual = TypeQualifier::None;
        u->qual = TypeQualifier::None;
        c = u;
    }
    if (!typeNodesEqual(a, c)) return false;
    // typeNodesEqual compares a pointer layer's qualifiers, not a base type's.
    for (auto x = a, y = c; x && y;) {
        if ((x->kind == TypeNode::Kind::Pointer && y->kind == TypeNode::Kind::Pointer)) {
            x = x->pointee; y = y->pointee; continue;
        }
        if (x->kind == TypeNode::Kind::Array && y->kind == TypeNode::Kind::Array) {
            x = x->element; y = y->element; continue;
        }
        if (x->kind == TypeNode::Kind::Function || y->kind == TypeNode::Kind::Function) break;
        return cv(x->qual) == cv(y->qual);
    }
    return true;
}

// Structural equality for TypeNode trees. Compares Kind and recursively
// compares child nodes and relevant flags; does not consider source spans.
bool Semantic::typeNodesEqual(const std::shared_ptr<TypeNode> &a, const std::shared_ptr<TypeNode> &b) {
    if (a == b) return true;
    if (!a || !b) return false;
    if (a->kind != b->kind) return false;
    switch (a->kind) {
        case TypeNode::Kind::Builtin:
            if (a->simple != b->simple) return false;
            if (a->text != b->text) return false;
            return true;
        case TypeNode::Kind::Struct:
        case TypeNode::Kind::Union:
            // compare tag names if present
            if ((a->su && a->su->name.has_value()) != (b->su && b->su->name.has_value())) return false;
            if (a->su && b->su && a->su->name.has_value() && b->su->name.has_value()) return a->su->name == b->su->name;
            return true;
        case TypeNode::Kind::Enum:
            return a->text == b->text;
        case TypeNode::Kind::Pointer:
            if (a->ptrQual != b->ptrQual) return false;
            return typeNodesEqual(a->pointee, b->pointee);
        case TypeNode::Kind::Array:
            if (a->arrayIsStar != b->arrayIsStar) return false;
            if (a->arrayIsStatic != b->arrayIsStatic) return false;
            if (a->arrayQual != b->arrayQual) return false;
            // sizeExpr comparison: if both constant and integer literal, compare raw; otherwise ignore
            if (a->sizeExpr.has_value() != b->sizeExpr.has_value()) return false;
            if (a->sizeExpr.has_value() && b->sizeExpr.has_value()) {
                if (a->sizeExpr.value()->kind == Expr::Kind::Integer && b->sizeExpr.value()->kind == Expr::Kind::Integer) {
                    auto ia = std::dynamic_pointer_cast<IntegerLiteral>(a->sizeExpr.value());
                    auto ib = std::dynamic_pointer_cast<IntegerLiteral>(b->sizeExpr.value());
                    if (!ia || !ib) return false;
                    if (ia->raw != ib->raw) return false;
                }
            }
            return typeNodesEqual(a->element, b->element);
        case TypeNode::Kind::Function:
            if (a->hasParamTypeList != b->hasParamTypeList) return false;
            if (!typeNodesEqual(a->element, b->element)) return false;
            if (a->params.size() != b->params.size()) return false;
            for (size_t i = 0; i < a->params.size(); ++i) if (!typeNodesEqual(a->params[i], b->params[i])) return false;
            return true;
        case TypeNode::Kind::Qualified:
            return a->text == b->text;
    }
    return false;
}

// Redeclaration compatibility (C 6.2.7, 6.7.6.3p14): like typeNodesEqual, but a
// function type with no prototype (empty parameter list, `hasParamTypeList ==
// false`) is compatible with a prototyped function type that has the same return
// type — the composite type takes the prototype. Used only for redeclaration
// checks, not the stricter type-identity used by `_Generic`.
static bool redeclTypesCompatible(const std::shared_ptr<TypeNode> &a,
                                  const std::shared_ptr<TypeNode> &b) {
    if (a && b && a->kind == TypeNode::Kind::Function
        && b->kind == TypeNode::Kind::Function
        && (a->hasParamTypeList == false || b->hasParamTypeList == false)) {
        // Compatible iff the return types are compatible; the unprototyped side
        // imposes no parameter constraints.
        return Semantic::typeNodesEqual(a->element, b->element);
    }
    return Semantic::typeNodesEqual(a, b);
}

// Defined in the anonymous namespace lower in this TU.
namespace {
bool tcIsVoid(const std::shared_ptr<TypeNode> &t);
int tcArithKind(const std::shared_ptr<TypeNode> &t);
bool tcIsStructOrUnion(const std::shared_ptr<TypeNode> &t);
bool tcIsKnownScalar(const std::shared_ptr<TypeNode> &t);
bool tcIsKnownFloating(std::shared_ptr<TypeNode> t);
bool tcIsPointer(const std::shared_ptr<TypeNode> &t);
bool tcIsKnownIncomplete(std::shared_ptr<TypeNode> t,
                         const std::unordered_map<std::string, wvmcc::SourceSpan> &defs);
std::string tcTagName(std::shared_ptr<TypeNode> t);
}

// #193: whether two types are *positively* incompatible. Anything this cannot
// classify (an unresolved typedef-name, an enumeration against an integer
// type, `_Atomic` on one side only) counts as compatible, so a well-formed
// redeclaration is never rejected. Arithmetic types are compared by
// tcArithKind, so `long int` and `long` (spelled in either order) agree.
static bool typesPositivelyIncompatible(const Semantic &sem, std::shared_ptr<TypeNode> a,
                                        std::shared_ptr<TypeNode> b);

// #193: the type a parameter is taken as having when function types are
// compared (6.7.6.3p15): array and function types adjusted to pointers
// (6.7.6.3p7, p8), and the unqualified version of its type.
static std::shared_ptr<TypeNode> comparedParamType(const Semantic &sem, std::shared_ptr<TypeNode> t) {
    t = sem.resolveTypeNameTypedefs(t);
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    if (!t) return t;
    if (t->kind == TypeNode::Kind::Array || t->kind == TypeNode::Kind::Function) {
        auto p = std::make_shared<TypeNode>();
        p->kind = TypeNode::Kind::Pointer;
        p->pointee = t->kind == TypeNode::Kind::Array ? t->element : t;
        return p;
    }
    if (t->kind == TypeNode::Kind::Pointer && t->ptrQual != TypeQualifier::None) {
        auto p = std::make_shared<TypeNode>(*t);
        p->ptrQual = TypeQualifier::None;
        return p;
    }
    return t;
}

// #193: whether two function types are positively incompatible (6.7.6.3p15):
// the return types, and, when both have a parameter type list, the use of the
// ellipsis, the number of parameters and each parameter's type. With
// `skipParams` (an old-style definition is involved) only the return types
// are compared.
static bool functionTypesPositivelyIncompatible(const Semantic &sem,
                                                const std::shared_ptr<TypeNode> &a,
                                                const std::shared_ptr<TypeNode> &b,
                                                bool skipParams) {
    if (typesPositivelyIncompatible(sem, a->element, b->element)) return true;
    if (skipParams || !a->hasParamTypeList || !b->hasParamTypeList) return false;
    if (a->isVariadic != b->isVariadic) return true;
    if (a->params.size() != b->params.size()) return true;
    for (size_t i = 0; i < a->params.size(); ++i)
        if (typesPositivelyIncompatible(sem, comparedParamType(sem, a->params[i]),
                                        comparedParamType(sem, b->params[i])))
            return true;
    return false;
}

static bool typesPositivelyIncompatible(const Semantic &sem, std::shared_ptr<TypeNode> a,
                                        std::shared_ptr<TypeNode> b) {
    a = sem.resolveTypeNameTypedefs(a);
    b = sem.resolveTypeNameTypedefs(b);
    if (!a || !b || a == b) return false;
    using K = TypeNode::Kind;
    // A kind this classifies with certainty; an unknown one never conflicts.
    auto known = [](const std::shared_ptr<TypeNode> &t) {
        if (t->kind == K::Builtin) return tcIsVoid(t) || tcArithKind(t) >= 0;
        return t->kind != K::Qualified && t->kind != K::Enum;
    };
    if (a->kind != b->kind) return known(a) && known(b);
    switch (a->kind) {
        case K::Builtin:
            if (!known(a) || !known(b)) return false;
            if (tcIsVoid(a) || tcIsVoid(b)) return tcIsVoid(a) != tcIsVoid(b);
            return tcArithKind(a) != tcArithKind(b);
        case K::Struct:
        case K::Union:
            return !Semantic::typeNodesEqual(a, b);
        case K::Enum:
            return !a->text.empty() && !b->text.empty() && a->text != b->text;
        case K::Pointer:
            if (a->ptrQual != b->ptrQual) return true;
            return typesPositivelyIncompatible(sem, a->pointee, b->pointee);
        case K::Array:
            if (a->sizeExpr.has_value() && b->sizeExpr.has_value()
                && a->sizeExpr.value() && b->sizeExpr.value()
                && a->sizeExpr.value()->kind == Expr::Kind::Integer
                && b->sizeExpr.value()->kind == Expr::Kind::Integer) {
                auto ia = std::dynamic_pointer_cast<IntegerLiteral>(a->sizeExpr.value());
                auto ib = std::dynamic_pointer_cast<IntegerLiteral>(b->sizeExpr.value());
                if (ia && ib && ia->value != ib->value) return true;
            }
            return typesPositivelyIncompatible(sem, a->element, b->element);
        case K::Function:
            return functionTypesPositivelyIncompatible(sem, a, b, false);
        case K::Qualified:
            return false;
    }
    return false;
}

// #193: whether `decl`, or a definition of `name` in the translation unit, is
// an old-style (identifier-list) definition; parameter types are then not
// compared (that needs the default argument promotions, 6.7.6.3p15).
static bool oldStyleDefinitionInvolved(const TranslationUnitPtr &tu, const std::string &name,
                                       const DeclaratorPtr &decl) {
    auto hasIdentifierList = [](DeclaratorPtr d) {
        for (; d; d = d->inner.has_value() ? *d->inner : nullptr)
            if (d->kind == Declarator::Kind::Function && !d->function.identifierList.empty()) return true;
        return false;
    };
    if (hasIdentifierList(decl)) return true;
    if (!tu) return false;
    for (const auto &ext : tu->externals) {
        if (!ext) continue;
        auto fd = std::get_if<FunctionDefPtr>(&ext->decl);
        if (!fd || !*fd || !(*fd)->declarator) continue;
        if (declaratorName((*fd)->declarator) == name && hasIdentifierList((*fd)->declarator)) return true;
    }
    return false;
}

// Helper: determine whether an initializer is a constant (or composed of constants).
// Whether an expression is a valid constant for an object with static storage
// duration (6.6p7-9): an arithmetic constant expression, a null pointer
// constant, an address constant, or such combined with an integer constant.
// Broader than an integer constant expression — e.g. `(void (*)(int))0` (a
// null pointer constant cast to a function-pointer type) and `&obj` qualify.
bool Semantic::exprIsStaticInitConstant(const ExprPtr &e) const {
    if (!e) return false;
    if (e->kind == Expr::Kind::String) return true;
    if (e->kind == Expr::Kind::Float) return true;     // floating constant
    if (ConstExprEvaluator::isIntegerConstantExpr(e)) return true;
    // A bare identifier naming an array or function decays to an address
    // constant (`static int *p = arr;`, `static fn_t f = func;`); a scalar
    // object's value is not a constant.
    if (e->kind == Expr::Kind::Ident) {
        auto id = std::static_pointer_cast<IdentifierExpr>(e);
        return addressConstantNames_.count(id->name) != 0;
    }
    if (e->kind == Expr::Kind::Cast) {
        auto ce = std::static_pointer_cast<CastExpr>(e);
        // #280: a cast to an arithmetic type is part of an arithmetic constant
        // expression only when its operand is one (6.6p8); an address constant
        // has pointer type (6.6p9), so `(long)&obj` is neither. A cast to a
        // pointer type keeps an address or null pointer constant one.
        if (!castIsToPointer(e)) return exprIsArithmeticConstant(ce->expr);
        return exprIsStaticInitConstant(ce->expr);
    }
    if (e->kind == Expr::Kind::Unary) {
        auto ue = std::static_pointer_cast<UnaryExpr>(e);
        // address constant: &object; #265: not of a _Thread_local object,
        // which has thread storage duration (6.6p9, 6.2.4p4).
        if (ue->op == "&") return !addressOperandIsThreadLocal(ue->rhs);
        if (ue->op == "+" || ue->op == "-" || ue->op == "~" || ue->op == "!")
            return exprIsStaticInitConstant(ue->rhs);
    }
    if (e->kind == Expr::Kind::Binary) {
        auto be = std::static_pointer_cast<BinaryExpr>(e);
        if (be->op != ",")
            return exprIsStaticInitConstant(be->lhs) && exprIsStaticInitConstant(be->rhs);
    }
    if (e->kind == Expr::Kind::Ternary) {
        auto te = std::static_pointer_cast<TernaryExpr>(e);
        return exprIsStaticInitConstant(te->cond)
            && exprIsStaticInitConstant(te->thenExpr)
            && exprIsStaticInitConstant(te->elseExpr);
    }
    if (e->kind == Expr::Kind::Sizeof || e->kind == Expr::Kind::AlignOf) return true;
    // A file-scope compound literal has static storage duration (6.5.2.5p5).
    // An array one decays to an address constant (6.3.2.1p3, 6.6p9) when its
    // own initializer list is constant. #279: a scalar one, e.g. `(int){42}`,
    // is used by value: that is the value of an object, which no constant
    // expression accesses (6.6p7-p9), so it is not a static initializer
    // (6.7.9p4). (`&(int){42}` is an address constant, taken by the `&` case
    // above; a struct or union one is diagnosed where the object's
    // initializer is checked, #248.)
    if (e->kind == Expr::Kind::CompoundLiteral) {
        auto cl = std::static_pointer_cast<CompoundLiteral>(e);
        auto t = resolveTypeNameTypedefs(cl->type);
        // cl->type folds a parenthesized abstract declarator into a pointer,
        // so `(int (*[1])(int)){ 0 }` would read as scalar; the declarator
        // decides the outermost type.
        if (cl->typeName && cl->typeName->absDecl) {
            if (auto full = canonicalTypeRepr(cl->typeName->specs, cl->typeName->absDecl)) t = full;
        }
        while (t && t->kind == TypeNode::Kind::Qualified) t = t->pointee;
        if (t && t->kind != TypeNode::Kind::Array && t->kind != TypeNode::Kind::Struct
            && t->kind != TypeNode::Kind::Union)
            return false;
        std::vector<wvmcc::Diagnostic> tmp;
        return initializerIsConstant(cl->init, tmp);
    }
    return false;
}

bool Semantic::castIsToPointer(const ExprPtr &castExpr) const {
    auto ce = std::static_pointer_cast<CastExpr>(castExpr);
    auto to = resolveTypeNameTypedefs(ce->type);
    while (to && to->kind == TypeNode::Kind::Qualified) to = to->pointee;
    return to && to->kind == TypeNode::Kind::Pointer;
}

bool Semantic::exprIsArithmeticConstant(const ExprPtr &e) const {
    if (!e) return false;
    if (e->kind == Expr::Kind::Float) return true;
    if (ConstExprEvaluator::isIntegerConstantExpr(e)) return true;
    switch (e->kind) {
    case Expr::Kind::Ident: {
        // An enumeration constant not folded away (block scope), unless a
        // local declaration hides it.
        const auto &name = std::static_pointer_cast<IdentifierExpr>(e)->name;
        return !lookupLocal(name) && enumeratorNames_.count(name) != 0;
    }
    case Expr::Kind::Sizeof:
    case Expr::Kind::AlignOf:
        return true;
    case Expr::Kind::Cast:
        return !castIsToPointer(e)
            && exprIsArithmeticConstant(std::static_pointer_cast<CastExpr>(e)->expr);
    case Expr::Kind::Unary: {
        auto ue = std::static_pointer_cast<UnaryExpr>(e);
        return (ue->op == "+" || ue->op == "-" || ue->op == "~" || ue->op == "!")
            && exprIsArithmeticConstant(ue->rhs);
    }
    case Expr::Kind::Binary: {
        auto be = std::static_pointer_cast<BinaryExpr>(e);
        return be->op != "," && exprIsArithmeticConstant(be->lhs)
            && exprIsArithmeticConstant(be->rhs);
    }
    case Expr::Kind::Ternary: {
        auto te = std::static_pointer_cast<TernaryExpr>(e);
        return exprIsArithmeticConstant(te->cond) && exprIsArithmeticConstant(te->thenExpr)
            && exprIsArithmeticConstant(te->elseExpr);
    }
    default:
        return false;
    }
}

bool Semantic::initializerIsConstant(const InitializerPtr &init, std::vector<wvmcc::Diagnostic> &diagnostics) const {
    if (!init) return false;
    if (init->kind == Initializer::Kind::Expr) {
        if (!init->expr) return false;
        return exprIsStaticInitConstant(init->expr);
    }
    // list: all clauses' inits must be constant
    for (const auto &cl : init->clauses) {
        if (cl.init) {
            if (!initializerIsConstant(cl.init, diagnostics)) return false;
        } else {
            return false;
        }
        // if designator index present, ensure it's integer-constant
        for (const auto &d : cl.designators) {
            if (d.kind == Designator::Kind::Index) {
                if (!d.index || !ConstExprEvaluator::isIntegerConstantExpr(*d.index)) {
                    wvmcc::Diagnostic diag;
                    diag.severity = wvmcc::Diagnostic::Severity::Error;
                    diag.message = "designator index must be an integer constant expression";
                    if (d.index) diag.span = d.index.value()->span;
                    diagnostics.push_back(std::move(diag));
                    return false;
                }
            }
        }
    }
    return true;
}
// Check designator indexes across an initializer (regardless of storage class)
static bool checkDesignatorIndexes(const InitializerPtr &init, std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!init) return true;
    if (init->kind == Initializer::Kind::Expr) return true;
    for (const auto &cl : init->clauses) {
        for (const auto &d : cl.designators) {
            if (d.kind == Designator::Kind::Index) {
                if (!d.index || !ConstExprEvaluator::isIntegerConstantExpr(*d.index)) {
                    wvmcc::Diagnostic diag;
                    diag.severity = wvmcc::Diagnostic::Severity::Error;
                    diag.message = "designator index must be an integer constant expression";
                    if (d.index) diag.span = d.index.value()->span;
                    diagnostics.push_back(std::move(diag));
                    return false;
                }
            }
        }
        if (cl.init) {
            if (!checkDesignatorIndexes(cl.init, diagnostics)) return false;
        }
    }
    return true;
}
// Find the first array declarator (outermost-first) that has no size expression
static DeclaratorPtr findFirstArrayDeclaratorWithoutSize(const DeclaratorPtr &d) {
    if (!d) return nullptr;
    DeclaratorPtr cur = d;
    while (cur) {
        if (cur->kind == Declarator::Kind::Array) {
            if (!cur->array.size.has_value()) return cur;
        }
        if (cur->inner.has_value()) cur = cur->inner.value(); else break;
    }
    return nullptr;
}

// Create an integer literal expression node for a given numeric value
static ExprPtr makeIntegerLiteral(long long v) {
    auto il = make_ast<IntegerLiteral>();
    il->kind = Expr::Kind::Integer;
    il->value = v;
    il->raw = std::to_string(v);
    return il;
}

// C 6.7.6.2p1: the size expression of an array declarator, when it is an
// integer constant expression, shall have a value greater than zero. Walk all
// array layers of a declarator and diagnose any constant non-positive size.
// Non-constant sizes (VLAs) are not checked here.
static void checkArraySizes(const DeclaratorPtr &decl, std::vector<wvmcc::Diagnostic> &diagnostics) {
    DeclaratorPtr cur = decl;
    while (cur) {
        if (cur->kind == Declarator::Kind::Array && cur->array.size.has_value() && cur->array.size.value()) {
            const auto &sz = cur->array.size.value();
            if (ConstExprEvaluator::isIntegerConstantExpr(sz)) {
                auto v = ConstExprEvaluator::evalIntegerConstantExpr(sz);
                if (v.has_value() && *v <= 0) {
                    wvmcc::Diagnostic diag; diag.severity = wvmcc::Diagnostic::Severity::Error;
                    diag.message = (*v == 0)
                        ? "array size must be greater than zero"
                        : "array size is negative";
                    // #219: a parenthesized size is located at its `(`, as host cc does
                    diag.span = sz->parenSpan.value_or(sz->span);
                    diagnostics.push_back(std::move(diag));
                }
            }
        }
        if (cur->inner.has_value()) cur = cur->inner.value(); else break;
    }
}

// #197: the members of a struct/union in declaration order. An anonymous
// struct/union member (a member declaration with no declarator) is one member
// whose name is empty (6.7.2.1p13).
static std::vector<std::pair<std::string, std::shared_ptr<TypeNode>>>
initMemberSlots(const std::shared_ptr<TypeNode> &type, const Semantic &sem) {
    std::vector<std::pair<std::string, std::shared_ptr<TypeNode>>> slots;
    if (!type || !type->su || !type->su->hasBody) return slots;
    for (const auto &m : type->su->members) {
        if (m.declarators.empty()) {
            for (const auto &ts : m.specifiers.typeSpecifiers) {
                if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion
                    || !ts.su || !ts.su->hasBody || ts.su->name.has_value())
                    continue;
                auto anon = std::make_shared<TypeNode>();
                anon->kind = ts.su->kind == StructOrUnionSpecifier::Kind::Struct
                                 ? TypeNode::Kind::Struct : TypeNode::Kind::Union;
                anon->su = ts.su;
                slots.emplace_back(std::string(), anon);
            }
            continue;
        }
        for (const auto &sd : m.declarators) {
            if (!sd.declarator) continue;
            auto name = declaratorName(sd.declarator);
            if (name.empty()) continue;
            DeclarationSpecifiers ms = m.specifiers;
            bool vm = false;
            slots.emplace_back(name, sem.buildTypeFromDeclaration(ms, sd.declarator, false, &vm));
        }
    }
    return slots;
}

// #197: the type of member `name` of `type`, looking inside anonymous members
// too; `throughAnonymous` tells whether one was passed. Null when no member
// has that name.
static std::shared_ptr<TypeNode> initMemberType(const std::shared_ptr<TypeNode> &type,
                                                const std::string &name, const Semantic &sem,
                                                bool *throughAnonymous = nullptr) {
    const auto slots = initMemberSlots(type, sem);
    // An anonymous member named by position, as normalizeBraceElision writes it.
    if (auto position = anonymousMemberDesignatorPosition(name))
        return (*position < slots.size() && slots[*position].first.empty())
                   ? slots[*position].second : nullptr;
    for (const auto &[n, t] : slots)
        if (!n.empty() && n == name) return t;
    for (const auto &[n, t] : slots) {
        if (!n.empty()) continue;
        if (auto found = initMemberType(t, name, sem)) {
            if (throughAnonymous) *throughAnonymous = true;
            return found;
        }
    }
    return nullptr;
}

// #184: 6.7.9p6 — the index of a `[n]` designator shall be less than the size
// of the array it designates, at every step of a designator list: in
// `.arr[5]` the current object for `[5]` is `arr` (6.7.9p17). Runs on file-
// and block-scope initializers alike and descends into braced lists, following
// designated clauses exactly and undesignated ones by position. Once a value
// without braces has filled part of an aggregate (brace elision), or a clause
// with a designator list has moved the position inside a member, later
// undesignated braced lists are not followed until the next single designator:
// their subobject is not known here, and checking them against a guessed type
// could report an error that is not there.
// #216: with `excess` (block scope, where validateInitializerAgainstType does
// not run), an undesignated value with no object left to initialize is an
// error too (6.7.9p2): past the end of an array of known size, past the last
// member of a struct, or after any clause of a union.
static void checkDesignatorIndexRanges(const std::shared_ptr<TypeNode> &typeIn,
                                       const InitializerPtr &init,
                                       std::vector<wvmcc::Diagnostic> &diagnostics,
                                       const Semantic &sem, bool excess = false) {
    auto unqual = [](std::shared_ptr<TypeNode> t) {
        while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
        return t;
    };
    auto isAggregate = [](const std::shared_ptr<TypeNode> &t) {
        return t && (t->kind == TypeNode::Kind::Array || t->kind == TypeNode::Kind::Struct
                     || t->kind == TypeNode::Kind::Union);
    };
    const auto type = unqual(typeIn);
    if (!type || !init || init->kind != Initializer::Kind::List) return;
    const bool isArray = type->kind == TypeNode::Kind::Array;
    if (!isArray && type->kind != TypeNode::Kind::Struct && type->kind != TypeNode::Kind::Union)
        return;
    const auto slots = isArray ? decltype(initMemberSlots(type, sem)){} : initMemberSlots(type, sem);
    size_t pos = 0;      // position of the next undesignated clause
    bool known = true;   // whether `pos` is known (see above)
    for (const auto &cl : init->clauses) {
        std::shared_ptr<TypeNode> sub;
        if (!cl.designators.empty()) {
            auto cur = type;
            for (const auto &d : cl.designators) {
                cur = unqual(cur);
                if (!cur) break;
                if (d.kind == Designator::Kind::Index) {
                    // #195, #214: 6.7.9p6, an index designator only for an array.
                    if (cur->kind != TypeNode::Kind::Array) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "index designator applied to non-array type";
                        diag.span = d.span;
                        diagnostics.push_back(std::move(diag));
                        cur = nullptr;
                        break;
                    }
                    // A missing or non-constant index is not checked here.
                    if (!d.index) { cur = nullptr; break; }
                    auto idx = ConstExprEvaluator::evalIntegerConstantExpr(d.index.value());
                    if (!idx) { cur = nullptr; break; }
                    // #202: the same 6.7.9p6 sentence: the index shall be nonnegative.
                    if (*idx < 0) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "designator index is negative";
                        diag.span = d.index.value()->span;
                        diagnostics.push_back(std::move(diag));
                        cur = nullptr;
                        break;
                    }
                    if (cur->sizeExpr.has_value()) {
                        auto size = ConstExprEvaluator::evalIntegerConstantExpr(cur->sizeExpr.value());
                        if (size && *idx >= *size) {
                            Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                            diag.message = "designator index out of range";
                            diag.span = d.index.value()->span;
                            diagnostics.push_back(std::move(diag));
                            cur = nullptr;
                            break;
                        }
                    }
                    cur = cur->element;
                } else {
                    // #214: 6.7.9p7, a member designator only for a struct or union.
                    if (cur->kind != TypeNode::Kind::Struct && cur->kind != TypeNode::Kind::Union) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "member designator applied to non-struct/union type";
                        diag.span = d.span;
                        diagnostics.push_back(std::move(diag));
                        cur = nullptr;
                        break;
                    }
                    // #209: 6.7.9p7, the member shall be one of the current
                    // object's, reported at its name. This check runs at both
                    // scopes and in nested braces, so it is the only place that
                    // reports it. Designators normalizeBraceElision creates
                    // always name a member.
                    auto found = initMemberType(cur, d.member, sem);
                    if (!found) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "designator refers to unknown member '" + d.member + "'";
                        diag.span = d.nameSpan;
                        diagnostics.push_back(std::move(diag));
                    }
                    cur = found;
                    if (!cur) break;
                }
            }
            sub = cur;
            // Where the next undesignated clause goes.
            known = false;
            if (cl.designators.size() == 1) {
                const auto &d = cl.designators.front();
                if (isArray && d.kind == Designator::Kind::Index && d.index) {
                    if (auto idx = ConstExprEvaluator::evalIntegerConstantExpr(d.index.value());
                        idx && *idx >= 0) {
                        pos = (size_t)*idx + 1;
                        known = true;
                    }
                } else if (!isArray && d.kind == Designator::Kind::Member) {
                    for (size_t k = 0; k < slots.size(); ++k)
                        if (!slots[k].first.empty() && slots[k].first == d.member) {
                            pos = k + 1;
                            known = true;
                            break;
                        }
                }
                // As below: a value without braces for an aggregate starts
                // brace elision (#216: `.in = 1, 2` fills `in`).
                auto s = unqual(sub);
                if (known && cl.init && cl.init->kind == Initializer::Kind::Expr && isAggregate(s)
                    && !(s->kind == TypeNode::Kind::Array && cl.init->expr
                         && cl.init->expr->kind == Expr::Kind::String))
                    known = false;
            }
        } else if (known) {
            if (excess) {
                bool past;
                if (isArray) {
                    past = false;
                    if (type->sizeExpr.has_value())
                        if (auto len = ConstExprEvaluator::evalIntegerConstantExpr(type->sizeExpr.value()))
                            past = *len >= 0 && pos >= (size_t)*len;
                } else if (type->kind == TypeNode::Kind::Union) {
                    past = pos > 0;
                } else {
                    past = pos >= slots.size();
                }
                if (past) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "excess elements in initializer";
                    diag.span = cl.init ? (cl.init->expr ? cl.init->expr->span : cl.init->span)
                                        : init->span;
                    diagnostics.push_back(std::move(diag));
                    return;
                }
            }
            if (isArray) sub = type->element;
            else if (pos < slots.size() && (type->kind == TypeNode::Kind::Struct || pos == 0))
                sub = slots[pos].second;
            ++pos;
            // A value without braces for an aggregate starts brace elision,
            // except a string literal for a character array.
            auto s = unqual(sub);
            if (cl.init && cl.init->kind == Initializer::Kind::Expr && isAggregate(s)
                && !(s->kind == TypeNode::Kind::Array && cl.init->expr
                     && cl.init->expr->kind == Expr::Kind::String))
                known = false;
        }
        // #331: a string literal nested in the list, at block scope (`excess`;
        // validateInitializerAgainstType checks it at file scope).
        if (excess && sub && cl.init && cl.init->kind == Initializer::Kind::Expr && cl.init->expr
            && cl.init->expr->kind == Expr::Kind::String)
            sem.diagnoseStringArrayInit(sub, cl.init, diagnostics);
        if (sub && cl.init && cl.init->kind == Initializer::Kind::List)
            checkDesignatorIndexRanges(sub, cl.init, diagnostics, sem, excess);
    }
}

// Recursive validation of an initializer against a TypeNode. This implements
// a conservative, structural traversal of aggregate initializers to:
// - validate nested initializer forms (list vs expr) against subobject types
// - complete array sizes for arrays of unknown size when initializer-list
//   without designators is provided
// - report simple excess-element and unknown-member designator errors
// #183: brace elision for static initializers (6.7.9p17, p20): file scope,
// and since #197 block-scope `static` objects too. A
// subaggregate whose initializer does not begin with `{` takes only as many
// clauses as it has members or elements; the rest go to the next member of
// the enclosing aggregate. normalizeBraceElision rewrites such a list into its
// fully braced form in place (`{ 1, 2, 3 }` for `struct { struct { int x, y; }
// in; int z; }` becomes `{ { 1, 2 }, 3 }`), so the checks below and the
// static-data encoder see one clause per member or element. Members are taken
// in declaration order; an anonymous struct/union member is one member (#197),
// named by position when the rewrite needs a designator for it (see
// anonymousMemberDesignatorName). A designator chain (`.m.n`) followed by
// undesignated clauses becomes a braced list for its first member, so those
// clauses continue inside the member after the designated subobject and then
// outward (6.7.9p17, as block scope does since #182): `{ .in.x = 1, 2 }`
// becomes `{ .in = { .x = 1, 2 } }`.
namespace {
struct ElisionSlots {
    std::vector<std::shared_ptr<TypeNode>> types; // struct/union member types
    std::shared_ptr<TypeNode> element;            // array element type
    std::optional<size_t> length;                 // array length, if known
    bool isArray = false;
    bool ok = false;
    std::shared_ptr<TypeNode> at(size_t k) const {
        if (isArray) return (!length || k < *length) ? element : nullptr;
        return k < types.size() ? types[k] : nullptr;
    }
};

std::shared_ptr<TypeNode> unqualified(std::shared_ptr<TypeNode> t) {
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    return t;
}

ElisionSlots elisionSlots(const std::shared_ptr<TypeNode> &type, const Semantic &sem) {
    ElisionSlots s;
    auto t = unqualified(type);
    if (!t) return s;
    if (t->kind == TypeNode::Kind::Array && t->element) {
        s.isArray = true;
        s.element = t->element;
        if (t->sizeExpr.has_value()) {
            auto v = ConstExprEvaluator::evalIntegerConstantExpr(t->sizeExpr.value());
            if (!v.has_value() || *v < 0) return s;
            s.length = (size_t)*v;
        }
        s.ok = true;
        return s;
    }
    if ((t->kind == TypeNode::Kind::Struct || t->kind == TypeNode::Kind::Union)
        && t->su && t->su->hasBody) {
        // #197: an anonymous member is one slot, in declaration order. #200:
        // every member of a union too, so a designator can name any of them;
        // a value without a designator still goes to the first member only
        // (gatherElided and normalizeBraceElision stop after it).
        for (const auto &slot : initMemberSlots(t, sem))
            s.types.push_back(slot.second);
        s.ok = true;
    }
    return s;
}

bool isElidableAggregate(const std::shared_ptr<TypeNode> &type) {
    auto t = unqualified(type);
    return t && ((t->kind == TypeNode::Kind::Array && t->element)
                 || ((t->kind == TypeNode::Kind::Struct || t->kind == TypeNode::Kind::Union)
                     && t->su && t->su->hasBody));
}

// Does clause `cl` start an elided subaggregate of `target`? Only a scalar
// expression does; a string literal for a char array is that array's whole
// initializer (6.7.9p14).
bool startsElision(const std::shared_ptr<TypeNode> &target, const InitClause &cl) {
    if (!cl.init || cl.init->kind != Initializer::Kind::Expr || !isElidableAggregate(target))
        return false;
    auto t = unqualified(target);
    if (t->kind == TypeNode::Kind::Array && cl.init->expr
        && cl.init->expr->kind == Expr::Kind::String)
        return false;
    return true;
}

// The slot designator `d` selects in `type`: an element index or a member's
// position among the members (#197: an anonymous member counts as one, and is
// named by position). A member inside an anonymous member is not a slot of
// `type`; expandAnonymousDesignators first adds the anonymous member's own
// designator.
std::optional<size_t> slotIndex(const std::shared_ptr<TypeNode> &type, const ElisionSlots &slots,
                                const Designator &d, const Semantic &sem) {
    auto t = unqualified(type);
    if (d.kind == Designator::Kind::Index && slots.isArray && d.index) {
        auto v = ConstExprEvaluator::evalIntegerConstantExpr(d.index.value());
        if (!v.has_value() || *v < 0) return std::nullopt;
        return (size_t)*v;
    }
    if (d.kind == Designator::Kind::Member && !slots.isArray && t && t->su) {
        const auto members = initMemberSlots(t, sem);
        if (auto position = anonymousMemberDesignatorPosition(d.member))
            return (*position < members.size() && members[*position].first.empty())
                       ? std::optional<size_t>(*position) : std::nullopt;
        for (size_t k = 0; k < members.size(); ++k)
            if (!members[k].first.empty() && members[k].first == d.member) return k;
    }
    return std::nullopt;
}

// #197: `designators` with a designator for each anonymous member a member
// designator passes through, so every designator names a slot of the object
// before it: in `struct { int a; struct { int p, q; }; int z; }`, `.q` becomes
// `.#anon:1.q`. Designators after one that cannot be followed are kept as
// written.
std::vector<Designator> expandAnonymousDesignators(const std::shared_ptr<TypeNode> &type,
                                                   const std::vector<Designator> &designators,
                                                   const Semantic &sem) {
    std::vector<Designator> out;
    auto cur = unqualified(type);
    for (const auto &d : designators) {
        if (!cur) { out.push_back(d); continue; }
        if (d.kind == Designator::Kind::Index) {
            out.push_back(d);
            cur = cur->kind == TypeNode::Kind::Array ? unqualified(cur->element) : nullptr;
            continue;
        }
        if (cur->kind != TypeNode::Kind::Struct && cur->kind != TypeNode::Kind::Union) {
            out.push_back(d);
            cur = nullptr;
            continue;
        }
        for (;;) {
            const auto members = initMemberSlots(cur, sem);
            std::shared_ptr<TypeNode> direct;
            if (auto position = anonymousMemberDesignatorPosition(d.member)) {
                if (*position < members.size() && members[*position].first.empty())
                    direct = members[*position].second;
            } else {
                for (const auto &m : members)
                    if (!m.first.empty() && m.first == d.member) { direct = m.second; break; }
            }
            if (direct) {
                out.push_back(d);
                cur = unqualified(direct);
                break;
            }
            size_t k = 0;
            for (; k < members.size(); ++k)
                if (members[k].first.empty() && initMemberType(members[k].second, d.member, sem))
                    break;
            if (k == members.size()) {          // unknown member: reported elsewhere
                out.push_back(d);
                cur = nullptr;
                break;
            }
            Designator anon;
            anon.kind = Designator::Kind::Member;
            anon.member = anonymousMemberDesignatorName(k);
            out.push_back(anon);
            cur = unqualified(members[k].second);
        }
    }
    return out;
}

void normalizeBraceElision(const std::shared_ptr<TypeNode> &type, const InitializerPtr &init,
                           const Semantic &sem);

// #317: while Semantic::checkEmptyAggregateInit runs normalizeBraceElision on
// a copy, the clauses that start the elided initializer of a member or element
// with no scalar member: gatherElided takes no clause for it. Codegen's
// initializer walk rejects such a clause at the level of a brace (a nested
// elided subaggregate passes over an empty member instead); these are the
// same two places in the rewrite. Null otherwise.
std::vector<wvmcc::SourceSpan> *g_noLeafClauses = nullptr;
// Where codegen's #207 diagnostic points: the clause's expression.
wvmcc::SourceSpan noLeafSpan(const InitClause &cl) {
    if (cl.init && cl.init->expr) return cl.init->expr->span;
    return cl.init ? cl.init->span : wvmcc::SourceSpan{};
}

// Build the braced list for elided subaggregate `type` from src[i...], taking
// clauses until the subaggregate is full or a designator is met. The first
// clause may carry the designator that selected this subaggregate; it stays on
// the outer clause.
InitializerPtr gatherElided(const std::shared_ptr<TypeNode> &type,
                            const std::vector<InitClause> &src, size_t &i,
                            const Semantic &sem) {
    auto out = std::make_shared<Initializer>();
    out->kind = Initializer::Kind::List;
    if (i < src.size() && src[i].init) out->span = src[i].init->span;
    ElisionSlots slots = elisionSlots(type, sem);
    for (size_t k = 0; slots.ok && i < src.size(); ++k) {
        auto slot = slots.at(k);
        if (!slot) break;
        if (k > 0 && !src[i].designators.empty()) break;
        InitClause c;
        c.init = src[i].init;
        if (startsElision(slot, src[i])) {
            c.init = gatherElided(slot, src, i, sem);
        } else {
            if (c.init && c.init->kind == Initializer::Kind::List)
                normalizeBraceElision(slot, c.init, sem);
            ++i;
        }
        out->clauses.push_back(std::move(c));
        if (!slots.isArray && unqualified(type)->kind == TypeNode::Kind::Union) break;
    }
    return out;
}

// Build the braced list for `type` from the clause src[i] whose designator
// chain continues with chain[from...] inside `type`, followed by the
// undesignated clauses after it, up to the end of `type`. Returns null when
// the chain cannot be followed; the caller then leaves its list as written.
InitializerPtr gatherChain(const std::shared_ptr<TypeNode> &type,
                           const std::vector<Designator> &chain, size_t from,
                           const std::vector<InitClause> &src, size_t &i,
                           const Semantic &sem) {
    ElisionSlots slots = elisionSlots(type, sem);
    if (!slots.ok) return nullptr;
    auto k = slotIndex(type, slots, chain[from], sem);
    if (!k) return nullptr;
    auto slot = slots.at(*k);
    if (!slot) return nullptr;
    auto out = std::make_shared<Initializer>();
    out->kind = Initializer::Kind::List;
    if (src[i].init) out->span = src[i].init->span;
    InitClause c;
    c.designators = {chain[from]};
    if (from + 1 < chain.size()) {
        c.init = gatherChain(slot, chain, from + 1, src, i, sem);
        if (!c.init) return nullptr;
    } else if (startsElision(slot, src[i])) {
        const size_t before = i;
        c.init = gatherElided(slot, src, i, sem);
        if (i == before && g_noLeafClauses) {   // #317: nothing took the value
            g_noLeafClauses->push_back(noLeafSpan(src[i]));
            ++i;
        }
    } else {
        c.init = src[i].init;
        if (c.init && c.init->kind == Initializer::Kind::List)
            normalizeBraceElision(slot, c.init, sem);
        ++i;
    }
    out->clauses.push_back(std::move(c));
    if (!slots.isArray && unqualified(type)->kind == TypeNode::Kind::Union) return out;
    for (size_t n = *k + 1; i < src.size() && src[i].designators.empty(); ++n) {
        auto next = slots.at(n);
        if (!next) break;
        InitClause p;
        p.init = src[i].init;
        if (startsElision(next, src[i])) {
            p.init = gatherElided(next, src, i, sem);
        } else {
            if (p.init && p.init->kind == Initializer::Kind::List)
                normalizeBraceElision(next, p.init, sem);
            ++i;
        }
        out->clauses.push_back(std::move(p));
    }
    return out;
}

void normalizeBraceElision(const std::shared_ptr<TypeNode> &type, const InitializerPtr &init,
                           const Semantic &sem) {
    if (!init || init->kind != Initializer::Kind::List) return;
    ElisionSlots slots = elisionSlots(type, sem);
    if (!slots.ok) return;
    auto t = unqualified(type);
    std::vector<InitClause> out;
    const auto &src = init->clauses;
    size_t cursor = 0;
    size_t i = 0;
    while (i < src.size()) {
        const InitClause &cl = src[i];
        // #200: a union has no member after the one a clause initializes, so a
        // value without a designator after the first clause has no place;
        // it is kept as written for the checks after this to report.
        if (!slots.isArray && t->kind == TypeNode::Kind::Union && !out.empty()
            && cl.designators.empty()) {
            for (; i < src.size(); ++i) out.push_back(src[i]);
            break;
        }
        // #197: a designator for a member inside an anonymous member goes
        // through that anonymous member's own (positional) designator.
        const std::vector<Designator> chain = cl.designators.empty()
            ? cl.designators : expandAnonymousDesignators(type, cl.designators, sem);
        const bool throughAnonymous = chain.size() > cl.designators.size();
        if (!chain.empty()) {
            auto k = slotIndex(type, slots, chain.front(), sem);
            if (!k) return;
            cursor = *k;
        }
        auto slot = slots.at(cursor);
        if (!slot) {                                 // past the end: keep the rest as written
            for (; i < src.size(); ++i) out.push_back(src[i]);
            break;
        }
        InitClause c;
        c.designators = cl.designators;
        if (chain.size() > 1) {
            // Through an anonymous member the list is always rewritten, so the
            // value lands, elided or not, in the member the designator names.
            if (throughAnonymous || (i + 1 < src.size() && src[i + 1].designators.empty())) {
                c.designators = {chain.front()};
                c.init = gatherChain(slot, chain, 1, src, i, sem);
                if (!c.init) return;
            } else {
                c.init = cl.init;
                ++i;
            }
        } else if (startsElision(slot, cl)) {
            const size_t before = i;
            c.init = gatherElided(slot, src, i, sem);
            if (i == before && g_noLeafClauses) {   // #317: nothing took the value
                g_noLeafClauses->push_back(noLeafSpan(src[i]));
                ++i;
            }
        } else {
            c.init = cl.init;
            if (c.init && c.init->kind == Initializer::Kind::List)
                normalizeBraceElision(slot, c.init, sem);
            ++i;
        }
        out.push_back(std::move(c));
        ++cursor;
        if (!slots.isArray && t->kind == TypeNode::Kind::Union && cl.designators.empty()) {
            for (; i < src.size(); ++i) out.push_back(src[i]);
            break;
        }
    }
    init->clauses = std::move(out);
}

// A copy of `init` whose lists are all new objects (the expressions are
// shared), so normalizeBraceElision can rewrite it without changing `init`.
InitializerPtr cloneInitializer(const InitializerPtr &init) {
    if (!init) return init;
    auto out = std::make_shared<Initializer>(*init);
    for (auto &c : out->clauses) c.init = cloneInitializer(c.init);
    return out;
}

bool isCharLikeElement(const std::shared_ptr<TypeNode> &elem) {
    auto e = unqualified(elem);
    if (!e || e->kind != TypeNode::Kind::Builtin) return false;
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    for (auto st : e->simple)
        if (st == S::Char || st == S::Short || st == S::Int || st == S::Long
            || st == S::Unsigned || st == S::Signed) return true;
    return e->text == "char";
}
} // namespace

// #232: the length that completes array type `type` of unknown size from its
// initializer (6.7.9p22): the largest element index initialized, plus one.
// - A string literal, alone or as the only clause in braces (6.7.9p14), for
//   an array of character type: its element count plus one.
// - A list: counted on a fully braced copy (normalizeBraceElision), so a
//   value without braces for an aggregate element takes as many values as the
//   element has (6.7.9p20); a designator `[k]` moves to element k and every
//   clause then moves on by one (p17). The initializer itself is not changed.
// Returns nothing when there is nothing to complete from.
static std::optional<long long> completedArrayLength(const std::shared_ptr<TypeNode> &type,
                                                     const InitializerPtr &init,
                                                     const Semantic &sem) {
    if (!type || type->kind != TypeNode::Kind::Array || !init) return std::nullopt;
    auto stringLength = [&](const InitializerPtr &i) -> std::optional<long long> {
        if (!i || i->kind != Initializer::Kind::Expr || !i->expr
            || i->expr->kind != Expr::Kind::String || !isCharLikeElement(type->element))
            return std::nullopt;
        auto sl = std::dynamic_pointer_cast<StringLiteral>(i->expr);
        if (!sl) return std::nullopt;
        return static_cast<long long>(sl->elementCount()) + 1;   // #168: elements, not bytes
    };
    if (init->kind == Initializer::Kind::Expr) return stringLength(init);
    if (init->clauses.size() == 1 && init->clauses[0].designators.empty())
        if (auto n = stringLength(init->clauses[0].init)) return n;
    auto braced = cloneInitializer(init);
    normalizeBraceElision(type, braced, sem);
    long long cursor = 0, maxLen = 0;
    for (const auto &cl : braced->clauses) {
        if (!cl.designators.empty() && cl.designators.front().kind == Designator::Kind::Index
            && cl.designators.front().index)
            if (auto vi = ConstExprEvaluator::evalIntegerConstantExpr(cl.designators.front().index.value()))
                cursor = *vi;
        cursor += 1;
        if (cursor > maxLen) maxLen = cursor;
    }
    return maxLen;
}

// #235: 6.7.9p14 (and p15 for wide strings): the string literal that
// initializes an array of character type may be enclosed in braces, and
// `{ "abc" }` then means `"abc"`. The braced form is replaced by the string
// itself here, so sizing and code generation treat both alike; before, the
// string was taken as the value of element 0. Only exactly one clause, with no
// designator, for an array whose element is of character type.
static void unbraceStringInitializer(const std::shared_ptr<TypeNode> &type, InitializerPtr &init) {
    if (!type || type->kind != TypeNode::Kind::Array || !init || init->kind != Initializer::Kind::List)
        return;
    if (init->clauses.size() != 1 || !init->clauses[0].designators.empty()) return;
    const auto &c = init->clauses[0].init;
    if (!c || c->kind != Initializer::Kind::Expr || !c->expr || c->expr->kind != Expr::Kind::String)
        return;
    if (!isCharLikeElement(type->element)) return;
    InitializerPtr inner = c;
    init = inner;
}

// #235: complete declarator `unsized` (the array of unknown size in a
// declaration whose type is `type`) from `init` with completedArrayLength, so
// designators, brace elision and a braced string literal count at every scope.
// Returns false, changing nothing, when `type` is not an array of unknown size
// or there is nothing to complete from.
static bool completeDeclaredArraySize(const DeclaratorPtr &unsized,
                                      const std::shared_ptr<TypeNode> &type,
                                      const InitializerPtr &init, const Semantic &sem) {
    if (!unsized || !type || type->kind != TypeNode::Kind::Array) return false;
    if (type->sizeExpr.has_value()) {
        // validateInitializerAgainstType completes `type` with
        // completedArrayLength first at file scope; use that size.
        unsized->array.size = type->sizeExpr.value();
        return true;
    }
    auto len = completedArrayLength(type, init, sem);
    if (!len) return false;
    unsized->array.size = makeIntegerLiteral(*len);
    type->sizeExpr = unsized->array.size.value();
    return true;
}

// #287: the braced initializer of a declared scalar (a pointer too), `type`
// being the declared type. The list may not be empty (6.7.9p1: an
// initializer-list has at least one initializer; `{}` is C23), reported at
// its `{`; and a scalar's initializer is a single expression in at most one
// pair of braces (6.7.9p11), so a second pair is reported at its `{` when
// `reportNested`. Returns true when it reported.
static bool diagnoseScalarBraceForm(std::shared_ptr<TypeNode> type, const InitializerPtr &init,
                                    bool reportNested, std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!init || init->kind != Initializer::Kind::List) return false;
    while (type && type->kind == TypeNode::Kind::Qualified && type->pointee) type = type->pointee;
    if (!tcIsKnownScalar(type)) return false;
    if (init->clauses.empty()) {
        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
        diag.message = "empty initializer braces are not allowed before C23";
        diag.span = init->span;
        diagnostics.push_back(std::move(diag));
        return true;
    }
    if (reportNested && init->clauses.size() == 1 && init->clauses[0].init
        && init->clauses[0].init->kind == Initializer::Kind::List) {
        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
        diag.message = "invalid initializer for scalar";
        diag.span = init->clauses[0].init->span;
        diagnostics.push_back(std::move(diag));
        return true;
    }
    return false;
}

// #213: `declSpan` is the declarator's location, given only for a
// declaration's whole initializer (the top level). There a struct's excess
// element is reported by checkDeclaration's position check (#225), which
// follows designators the same way and covers arrays too; the recursive calls
// below, which get no declSpan, report the excess inside nested members, which
// that check does not look at. Each excess element is thus reported once.
static void validateInitializerAgainstType(const std::shared_ptr<TypeNode> &type, const InitializerPtr &init, std::vector<wvmcc::Diagnostic> &diagnostics, bool isStaticStorage, const Semantic &sem, const SourceSpan *declSpan = nullptr) {
    const bool topLevel = declSpan != nullptr;
    if (!type || !init) return;
    // #287: a declared scalar's `{}`, and a pointer's `{ { … } }` (the branch
    // below reports the other scalars' nested braces). A member's initializer
    // is not checked here.
    if (topLevel && diagnoseScalarBraceForm(type, init, type->kind == TypeNode::Kind::Pointer, diagnostics))
        return;
    // Scalars: expect an expression (or a single-element braced list)
    if (type->kind == TypeNode::Kind::Builtin || type->kind == TypeNode::Kind::Enum || type->kind == TypeNode::Kind::Qualified) {
        if (init->kind == Initializer::Kind::List) {
            size_t n = init->clauses.size();
            if (n == 0) return; // empty braced initializer -> OK
            if (n > 1) {
                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                diag.message = "too many initializers for scalar";
                // #213: at the first value with no place, as host cc does.
                diag.span = init->clauses[1].init ? init->clauses[1].init->span : init->span;
                diagnostics.push_back(std::move(diag));
            }
            // if exactly one, treat its nested init as an assignment-expression
            if (n == 1 && init->clauses[0].init) {
                if (init->clauses[0].init->kind == Initializer::Kind::Expr) return;
                // nested list for scalar -> error
                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                diag.message = "invalid initializer for scalar";
                diag.span = init->clauses[0].init ? init->clauses[0].init->span : init->span;
                diagnostics.push_back(std::move(diag));
            }
        }
        return;
    }

    // Arrays
    if (type->kind == TypeNode::Kind::Array) {
        auto elem = type->element;
        if (init->kind == Initializer::Kind::Expr) {
            // A declaration's own string-literal initializer is checked by the
            // caller; #331: one nested in a brace list is checked here.
            if (!topLevel) sem.diagnoseStringArrayInit(type, init, diagnostics);
            return;
        }
        // list form: support designated initializers and sequential mapping
        size_t nclauses = init->clauses.size();
        // detect if any designators exist at top level
        bool anyDesignators = false;
        for (const auto &cl : init->clauses) if (!cl.designators.empty()) { anyDesignators = true; break; }

        // Complete an unknown-size array from its initializer (6.7.9p22): the
        // size is the largest index initialized, plus one — counting both
        // designated indices and the sequential positions between/after them.
        // A designator `[k]` repositions the cursor to k; the next undesignated
        // clause goes to k+1. Computing the full extent up front (rather than
        // letting the first designator fix the size) is what lets a later, larger
        // index like `{[0]=1, [7]=8, [3]=4}` size the array to 8 instead of being
        // rejected as out of range.
        // #235: with completedArrayLength, as a compound literal is (#232), so
        // a braced string literal (6.7.9p14) is one string, not one element.
        if (!type->sizeExpr.has_value())
            if (auto len = completedArrayLength(type, init, sem))
                type->sizeExpr = makeIntegerLiteral(*len);

        // Helper to map a clause with designators to a subobject type
        auto mapDesignatorsToType = [&](const std::vector<Designator> &designators)->std::shared_ptr<TypeNode> {
            std::shared_ptr<TypeNode> cur = type;
            for (const auto &d : designators) {
                if (!cur) return nullptr;
                if (d.kind == Designator::Kind::Index) {
                    if (cur->kind != TypeNode::Kind::Array) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "index designator applied to non-array type";
                        diag.span = d.index ? d.index.value()->span : init->span;
                        diagnostics.push_back(std::move(diag));
                        return nullptr;
                    }
                    if (!d.index) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "missing index in designator";
                        diag.span = init->span;
                        diagnostics.push_back(std::move(diag));
                        return nullptr;
                    }
                    auto vi = ConstExprEvaluator::evalIntegerConstantExpr(d.index.value());
                    if (!vi.has_value()) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "designator index must be an integer constant expression";
                        diag.span = d.index.value()->span;
                        diagnostics.push_back(std::move(diag));
                        return nullptr;
                    }
                    long long idx = *vi;
                    // Complete array size if unknown
                    if (!cur->sizeExpr.has_value()) {
                        cur->sizeExpr = makeIntegerLiteral(idx + 1);
                    }
                    // An index past the end is reported by
                    // checkDesignatorIndexRanges (#184); continue mapping to
                    // the element type.
                    cur = cur->element;
                } else if (d.kind == Designator::Kind::Member) {
                    if (cur->kind != TypeNode::Kind::Struct && cur->kind != TypeNode::Kind::Union) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "member designator applied to non-struct/union type";
                        diag.span = init->span;
                        diagnostics.push_back(std::move(diag));
                        return nullptr;
                    }
                    // #197: also a member of an anonymous member.
                    auto memberType = initMemberType(cur, d.member, sem);
                    bool found = memberType != nullptr;
                    if (found) cur = memberType;
                    // An unknown member is reported by checkDesignatorIndexRanges
                    // (#209).
                    if (!found) return nullptr;
                }
            }
            return cur;
        };

        // If any designators present, map each clause individually
        if (anyDesignators) {
            for (const auto &cl : init->clauses) {
                if (!cl.designators.empty()) {
                    auto target = mapDesignatorsToType(cl.designators);
                    if (target && cl.init) validateInitializerAgainstType(target, cl.init, diagnostics, isStaticStorage, sem);
                } else {
                    // no designators: fall back to sequential mapping
                    // sequential mapping handled below after building member/element sequence
                }
            }
            // also handle non-designator clauses sequentially below by falling through
        }

        // Recurse per element for non-designated clauses (sequential mapping)
        for (size_t i = 0; i < nclauses; ++i) {
            const auto &cl = init->clauses[i];
            if (!cl.designators.empty()) continue; // already handled
            if (cl.init) validateInitializerAgainstType(elem, cl.init, diagnostics, isStaticStorage, sem);
        }
        // #242: an undesignated value past the last element of a nested array
        // is excess (6.7.9p2), placed by position as at the top level (#225,
        // which reports the top level): `[k]` moves to element k and every
        // clause then moves on by one (6.7.9p17). A designator this cannot
        // place leaves the position unknown and the check stops there.
        if (!topLevel && type->sizeExpr.has_value())
            if (auto len = ConstExprEvaluator::evalIntegerConstantExpr(type->sizeExpr.value());
                len && *len >= 0) {
                size_t pos = 0;
                for (const auto &cl : init->clauses) {
                    if (!cl.designators.empty()) {
                        const auto &des = cl.designators.front();
                        if (cl.designators.size() != 1 || des.kind != Designator::Kind::Index
                            || !des.index) break;
                        auto idx = ConstExprEvaluator::evalIntegerConstantExpr(des.index.value());
                        if (!idx || *idx < 0) break;
                        pos = (size_t)*idx + 1;
                        continue;
                    }
                    if (pos >= (size_t)*len) {
                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                        diag.message = "excess elements in initializer";
                        diag.span = cl.init ? cl.init->span : init->span;   // at the excess value
                        diagnostics.push_back(std::move(diag));
                        break;
                    }
                    ++pos;
                }
            }
        return;
    }

    // Structs: map initializer clauses to members in order (simple support)
    if (type->kind == TypeNode::Kind::Struct && type->su && type->su->hasBody) {
        // Build list of named members' type nodes
        std::vector<std::shared_ptr<TypeNode>> memberTypes;
        // #194: the name a member designator uses for each entry of
        // memberTypes; an anonymous member is named by its position, as
        // normalizeBraceElision writes it.
        std::vector<std::string> memberNames;
        size_t slotPosition = 0;   // position among initMemberSlots' members
        for (const auto &m : type->su->members) {
            for (const auto &sd : m.declarators) {
                if (sd.declarator) {
                    // #242: with a typedef-name resolved to its type, so a
                    // member of a typedef-named struct or array type is
                    // checked as that aggregate, not as a scalar.
                    memberTypes.push_back(sem.canonicalTypeRepr(m.specifiers, sd.declarator));
                    memberNames.push_back(declaratorName(sd.declarator));
                    if (!memberNames.back().empty()) ++slotPosition;
                }
            }
            // #197: an anonymous struct/union member (no declarators) is one
            // member, initialized by one clause like any aggregate member.
            for (const auto &ts : m.specifiers.typeSpecifiers) {
                if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su && ts.su->hasBody && m.declarators.empty()) {
                    auto anon = std::make_shared<TypeNode>();
                    anon->kind = ts.su->kind == StructOrUnionSpecifier::Kind::Struct
                                     ? TypeNode::Kind::Struct : TypeNode::Kind::Union;
                    anon->su = ts.su;
                    memberTypes.push_back(anon);
                    memberNames.push_back(anonymousMemberDesignatorName(slotPosition++));
                }
            }
        }
        // If initializer is an expr, it's invalid except when single-member aggregate? Conservative: error
        if (init->kind == Initializer::Kind::Expr) {
            Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
            diag.message = "invalid initializer for struct/union";
            // #213: at the declarator, as host cc does, for the whole initializer
            diag.span = declSpan ? *declSpan : init->span;
            diagnostics.push_back(std::move(diag));
            return;
        }
        // Map clauses in order to members
        size_t mcount = memberTypes.size();
        size_t ccount = init->clauses.size();
        size_t idx = 0;
        bool known = true;   // whether idx is the member the next clause goes to
        for (size_t i = 0; i < ccount; ++i) {
            const auto &cl = init->clauses[i];
            if (!cl.designators.empty()) {
                // Basic designated member check handled elsewhere. #194: the
                // next clause without a designator initializes the member
                // after the one this designator names (6.7.9p17). When that
                // member is not one of memberTypes, the clauses after it are
                // not checked until the next such designator.
                known = false;
                const auto &d = cl.designators.front();
                if (d.kind == Designator::Kind::Member)
                    for (size_t k = 0; k < mcount; ++k)
                        if (!memberNames[k].empty() && memberNames[k] == d.member) {
                            idx = k + 1;
                            known = true;
                            break;
                        }
                // #242: its initializer is checked against the subobject the
                // designator list reaches (6.7.9p17), as for a union below,
                // with each typedef-name resolved. A designator that does not
                // fit is reported by checkDesignatorIndexRanges; nothing is
                // checked here then.
                if (cl.init) {
                    std::shared_ptr<TypeNode> cur = type;
                    for (const auto &des : cl.designators) {
                        while (cur && cur->kind == TypeNode::Kind::Qualified && cur->pointee) cur = cur->pointee;
                        if (!cur) break;
                        if (des.kind == Designator::Kind::Index)
                            cur = cur->kind == TypeNode::Kind::Array ? cur->element : nullptr;
                        else
                            cur = (cur->kind == TypeNode::Kind::Struct || cur->kind == TypeNode::Kind::Union)
                                      ? initMemberType(cur, des.member, sem) : nullptr;
                        cur = sem.resolveTypeNameTypedefs(cur);
                    }
                    if (cur) validateInitializerAgainstType(cur, cl.init, diagnostics, isStaticStorage, sem);
                }
                continue;
            }
            if (!known) continue;
            if (idx >= mcount) {
                if (!topLevel) {   // #213: the top level is #225's (see above)
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "excess elements in initializer";
                    diag.span = cl.init ? cl.init->span : init->span;   // at the excess value
                    diagnostics.push_back(std::move(diag));
                }
                break;
            }
            if (cl.init) validateInitializerAgainstType(memberTypes[idx], cl.init, diagnostics, isStaticStorage, sem);
            idx++;
        }
        return;
    }

    // Unions: simple check — accept a single initializer for the first member or a designated member
    if (type->kind == TypeNode::Kind::Union && type->su && type->su->hasBody) {
        // #248: as for a struct above (6.7.9p4: an expression of union type
        // is never a constant expression).
        if (init->kind == Initializer::Kind::Expr) {
            Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
            diag.message = "invalid initializer for struct/union";
            diag.span = declSpan ? *declSpan : init->span;
            diagnostics.push_back(std::move(diag));
            return;
        }
        // #200: each clause initializes the union in turn and a later one
        // overrides an earlier one (6.7.9p17-p19). A value without a
        // designator initializes the first member, and only as the first
        // clause: after any clause there is no member left in a union for it
        // (6.7.9p2). A designator chain followed by values is rewritten by
        // normalizeBraceElision into one clause; when it was not (it could not
        // be followed), the values after it are not checked here.
        bool chainBefore = false;
        for (size_t i = 0; i < init->clauses.size(); ++i) {
            const auto &cl = init->clauses[i];
            // #196: a designated clause initializes the member it names
            // (6.7.9p7), so it is checked against that member, or against the
            // subobject a designator chain (`.in.y`) reaches. An unknown member
            // is reported by checkDeclaration; nothing is checked here then.
            if (!cl.designators.empty()) {
                chainBefore = cl.designators.size() > 1;
                if (!cl.init) continue;
                std::shared_ptr<TypeNode> cur = type;
                for (const auto &d : cl.designators) {
                    while (cur && cur->kind == TypeNode::Kind::Qualified && cur->pointee) cur = cur->pointee;
                    if (!cur) break;
                    if (d.kind == Designator::Kind::Index) {
                        cur = cur->kind == TypeNode::Kind::Array ? cur->element : nullptr;
                        continue;
                    }
                    // #197: also a member of an anonymous member.
                    cur = (cur->kind == TypeNode::Kind::Struct || cur->kind == TypeNode::Kind::Union)
                              ? initMemberType(cur, d.member, sem) : nullptr;
                    cur = sem.resolveTypeNameTypedefs(cur);   // #242: a typedef-named member
                }
                if (cur) validateInitializerAgainstType(cur, cl.init, diagnostics, isStaticStorage, sem);
                continue;
            }
            if (i > 0) {
                if (chainBefore) continue;
                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                diag.message = "excess elements in initializer";
                diag.span = cl.init ? cl.init->span : init->span;   // #213: at the excess value
                diagnostics.push_back(std::move(diag));
                return;
            }
            if (cl.init) {
                // the first member, which may be an anonymous struct/union (#197)
                const auto slots = initMemberSlots(type, sem);
                if (!slots.empty())
                    validateInitializerAgainstType(sem.resolveTypeNameTypedefs(slots.front().second),   // #242
                                                   cl.init, diagnostics, isStaticStorage, sem);
            }
        }
        return;
    }
}

// Create a compact signature string for a declaration's type/specifiers/declarator
static std::string signatureForDeclaration(const DeclarationPtr &d) {
    if (!d) return std::string();
    std::string s;

    // include top-level type qualifiers
    if (d->specifiers.typeQualFlags != TypeQualifier::None) {
        s += "quals:" + std::to_string(static_cast<int>(d->specifiers.typeQualFlags)) + ";";
    }

    // specifiers (including `_Atomic(inner)` handling)
    for (const auto &ts : d->specifiers.typeSpecifiers) {
        switch (ts.kind) {
            case DeclarationSpecifiers::TypeSpecifier::Kind::Simple:
                s += "simple:";
                for (auto st : ts.simple) s += std::to_string(static_cast<int>(st)) + ",";
                s += ";";
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion:
                s += (ts.su->kind == StructOrUnionSpecifier::Kind::Struct) ? "struct:" : "union:";
                if (ts.su->name) s += *ts.su->name; else s += "<anon>";
                s += ts.su->hasBody ? ":body;" : ":fwd;";
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::Enum:
                s += "enum:";
                if (ts.en->name) s += *ts.en->name; else s += "<anon>";
                s += ts.en->hasBody ? ":body;" : ":fwd;";
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::Atomic:
                s += "atomic:";
                if (ts.atomicInner) {
                    if (ts.atomicInner->typeQualFlags != TypeQualifier::None) s += "innerquals:" + std::to_string(static_cast<int>(ts.atomicInner->typeQualFlags)) + ";";
                    for (const auto &its : ts.atomicInner->typeSpecifiers) {
                        switch (its.kind) {
                            case DeclarationSpecifiers::TypeSpecifier::Kind::Simple:
                                s += "inner_simple:";
                                for (auto st : its.simple) s += std::to_string(static_cast<int>(st)) + ",";
                                s += ";";
                                break;
                            case DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion:
                                s += (its.su->kind == StructOrUnionSpecifier::Kind::Struct) ? "inner_struct:" : "inner_union:";
                                if (its.su->name) s += *its.su->name; else s += "<anon>";
                                s += its.su->hasBody ? ":body;" : ":fwd;";
                                break;
                            case DeclarationSpecifiers::TypeSpecifier::Kind::Enum:
                                s += "inner_enum:";
                                if (its.en->name) s += *its.en->name; else s += "<anon>";
                                s += its.en->hasBody ? ":body;" : ":fwd;";
                                break;
                            case DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName:
                                s += "inner_typedef:" + its.text + ";";
                                break;
                            case DeclarationSpecifiers::TypeSpecifier::Kind::Other:
                                s += "inner_other:" + its.text + ";";
                                break;
                            default:
                                break;
                        }
                    }
                }
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName:
                s += "typedef:" + ts.text + ";";
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::Other:
                s += "other:" + ts.text + ";";
                break;
        }
    }

    // declarator kind basics
    if (d->declarator) {
        s += "declkind:" + std::to_string(static_cast<int>(d->declarator->kind));
        if (d->declarator->kind == Declarator::Kind::Function) {
            s += ":params=" + std::to_string(d->declarator->function.params.size());
        }
    }

    // include pointer/array qualifiers in nested declarators
    auto cur = d->declarator;
    while (cur) {
        if (cur->kind == Declarator::Kind::Pointer) {
            if (cur->ptrQual != TypeQualifier::None) s += "ptrquals:" + std::to_string(static_cast<int>(cur->ptrQual)) + ";";
        } else if (cur->kind == Declarator::Kind::Array) {
            if (cur->array.qual != TypeQualifier::None) s += "arrquals:" + std::to_string(static_cast<int>(cur->array.qual)) + ";";
        }
        if (cur->inner.has_value()) cur = cur->inner.value(); else break;
    }

    return s;
}

// Strip qualifier-related substrings from a signature so structural comparison
// can ignore qualifiers. Removes 'quals:', 'innerquals:', 'ptrquals:', 'arrquals:'.
static std::string stripQualParts(const std::string &sig) {
    std::string out = sig;
    const std::vector<std::string> parts = {"quals:", "innerquals:", "ptrquals:", "arrquals:"};
    for (const auto &p : parts) {
        size_t pos = 0;
        while ((pos = out.find(p, pos)) != std::string::npos) {
            // find end of numeric value (terminated by ';')
            size_t semi = out.find(';', pos);
            if (semi == std::string::npos) { out.erase(pos); break; }
            out.erase(pos, semi - pos + 1);
        }
    }
    return out;
}
// Extract the identifier name from possibly-nested declarators
static std::string declaratorName(const DeclaratorPtr &d) {
    if (!d) return std::string();
    DeclaratorPtr cur = d;
    while (cur) {
        if (cur->kind == Declarator::Kind::Identifier) return cur->id.name;
        if (cur->inner.has_value()) cur = cur->inner.value();
        else break;
    }
    return std::string();
}

// Whether a declarator declares a function: whether the declared type is a
// function type. buildTypeFromDeclaration applies the layers innermost first,
// so the first pointer, array or function layer from the top of the chain is
// the outermost derivation. A function layer further in is the pointee or
// element of that layer: `void (*p)(int)` declares a pointer (#230).
static bool isFunctionDeclarator(const DeclaratorPtr &d) {
    if (!d) return false;
    DeclaratorPtr cur = d;
    while (cur) {
        if (cur->kind == Declarator::Kind::Function) return true;
        if (cur->kind == Declarator::Kind::Pointer || cur->kind == Declarator::Kind::Array)
            return false;
        if (cur->inner.has_value()) cur = cur->inner.value();
        else break;
    }
    return false;
}

// 6.7.2.1p3: a struct/union shall not contain a member of incomplete type — in
// particular not a (non-pointer) instance of itself, whose type is incomplete
// until the closing brace. Scans the struct/union bodies in `specs` and reports
// each self-containing member. Runs independent of any declarator so a bare
// `struct node { struct node next; };` is diagnosed.
static void checkStructSelfContainment(const DeclarationSpecifiers &specs,
                                       const wvmcc::SourceSpan &span,
                                       std::vector<wvmcc::Diagnostic> &diagnostics) {
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion)
            continue;
        if (!ts.su || !ts.su->hasBody || !ts.su->name.has_value()) continue;
        const std::string &tag = *ts.su->name;
        for (const auto &mem : ts.su->members) {
            // A member referencing the enclosing tag is a self-reference. (The
            // parser reuses the same specifier object for the member, so its
            // `hasBody` flag is not a reliable "incomplete" signal — match by
            // tag name and let the pointer check below allow `struct node*`.)
            bool selfRef = false;
            for (const auto &mts : mem.specifiers.typeSpecifiers) {
                if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion
                    && mts.su && mts.su->name.has_value() && *mts.su->name == tag) {
                    selfRef = true; break;
                }
            }
            if (!selfRef) continue;
            for (const auto &sd : mem.declarators) {
                if (!sd.declarator) continue;
                // A pointer anywhere in the declarator (`struct node *next`,
                // `struct node *a[3]`) puts the struct behind an indirection and
                // is fine; a direct object or array of the (still-incomplete)
                // struct is not.
                bool hasPointer = false;
                for (DeclaratorPtr cur = sd.declarator; cur;
                     cur = cur->inner.has_value() ? *cur->inner : nullptr) {
                    if (cur->kind == Declarator::Kind::Pointer) { hasPointer = true; break; }
                }
                if (!hasPointer) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "struct/union member has incomplete type (contains an instance of itself)";
                    diag.span = span;
                    diagnostics.push_back(std::move(diag));
                }
            }
        }
    }
}

// 6.7.6.2p1 / 6.7.6.3p1: a function declarator shall not specify a return type
// that is a function or array type, and an array element type shall not be a
// function type. Detect the direct Function/Array adjacency in a declarator
// chain (a pointer in between — `int (*f(void))[3]` — breaks it and is legal).
// Returns an error message or empty string.
// #321: the parser nests a later suffix outside an earlier one, so for
// `a[2](void)` (an array of functions) the Function layer holds the Array
// layer, and for `g(void)[2]` (a function returning an array) the reverse;
// the two messages used to be the other way round.
static std::string illegalFuncArrayCombo(const DeclaratorPtr &d) {
    DeclaratorPtr cur = d;
    while (cur && cur->inner.has_value() && *cur->inner) {
        auto inner = *cur->inner;
        if (cur->kind == Declarator::Kind::Function) {
            if (inner->kind == Declarator::Kind::Array)
                return "array element type may not be a function type";
            if (inner->kind == Declarator::Kind::Function)
                return "function return type may not be a function type";
        }
        if (cur->kind == Declarator::Kind::Array
            && inner->kind == Declarator::Kind::Function)
            return "function return type may not be an array type";
        cur = inner;
    }
    return "";
}

// 6.7.2p2: the multiset of simple type-specifiers in a declaration shall be one
// of a fixed list of valid combinations. Returns a non-empty error message for
// a positively-invalid multiset (e.g. `signed unsigned`, `char int`,
// `float int`), or an empty string when the combination is valid or contains a
// struct/union/enum/typedef/atomic specifier (which this check ignores).
static std::string invalidSimpleTypeMultiset(const DeclarationSpecifiers &specs) {
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    int nVoid=0,nChar=0,nBool=0,nFloat=0,nDouble=0,nInt=0,nShort=0,nLong=0,
        nSigned=0,nUnsigned=0;
    bool sawSimple=false;
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::Simple) {
            // A non-simple specifier (struct/union/enum/typedef/atomic): leave
            // multiset validation to the type builder — don't risk a false flag.
            return "";
        }
        for (auto s : ts.simple) {
            sawSimple = true;
            switch (s) {
                case S::Void: nVoid++; break;
                case S::Char: nChar++; break;
                case S::Bool: nBool++; break;
                case S::Float: nFloat++; break;
                case S::Double: nDouble++; break;
                case S::Int: nInt++; break;
                case S::Short: nShort++; break;
                case S::Long: nLong++; break;
                case S::Signed: nSigned++; break;
                case S::Unsigned: nUnsigned++; break;
                default: return ""; // _Complex/_Imaginary — out of scope, don't flag
            }
        }
    }
    if (!sawSimple) return "";
    const char *dup = "duplicate type specifier in declaration";
    if (nVoid>1||nChar>1||nBool>1||nFloat>1||nDouble>1||nInt>1||nShort>1) return dup;
    if (nSigned>1||nUnsigned>1) return dup;
    if (nLong>2) return "too many 'long' specifiers";
    if (nSigned>0 && nUnsigned>0) return "both 'signed' and 'unsigned' in declaration";
    bool hasSign = (nSigned>0 || nUnsigned>0);
    if (nVoid>0 && (nChar||nBool||nFloat||nDouble||nInt||nShort||nLong||hasSign))
        return "'void' combined with another type specifier";
    if (nBool>0 && (nChar||nFloat||nDouble||nInt||nShort||nLong||hasSign))
        return "'_Bool' combined with another type specifier";
    if (nChar>0 && (nFloat||nDouble||nInt||nShort||nLong))
        return "'char' combined with an incompatible type specifier";
    if (nFloat>0 && (nDouble||nInt||nShort||nLong||hasSign||nChar))
        return "'float' combined with another type specifier";
    if (nDouble>0 && (nInt||nShort||hasSign||nChar)) // `long double` permitted
        return "'double' combined with an incompatible type specifier";
    if (nDouble>0 && nLong>1) return "too many 'long' specifiers";
    if (nShort>0 && nLong>0) return "both 'short' and 'long' in declaration";
    return "";
}

// Check whether a struct/union specifier contains at least one named member,
// directly or via anonymous nested structs/unions.
static bool structOrUnionHasNamedMember(const std::shared_ptr<StructOrUnionSpecifier> &su) {
    if (!su) return false;
    for (const auto &m : su->members) {
        // if any declarator in this member declares an identifier, we have a named member
        for (const auto &sd : m.declarators) {
            if (sd.declarator) {
                if (!declaratorName(sd.declarator).empty()) return true;
            }
        }
        // no declarators: could be an anonymous struct/union specifier in specifiers
        for (const auto &ts : m.specifiers.typeSpecifiers) {
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
                if (ts.su && ts.su->hasBody) {
                    if (structOrUnionHasNamedMember(ts.su)) return true;
                }
            }
        }
    }
    return false;
}
// A parameter list that is exactly `(void)` declares a function with no
// parameters (6.7.6.3p10); it must not become a parameter of type void.
static bool isLoneVoidParamList(const std::vector<Parameter> &fps) {
    if (fps.size() != 1 || fps[0].declarator) return false;
    for (const auto &ts : fps[0].specifiers.typeSpecifiers)
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple
            && ts.simple.size() == 1
            && ts.simple[0] == DeclarationSpecifiers::SimpleTypeSpecifier::Void)
            return true;
    return false;
}


// Build a simple TypeNode representation from declaration specifiers and a
// possibly-nested declarator. This produces a readable `repr` and sets the
// `kind` to a best-effort value. It also detects variably-modified types
// (VLAs) when array sizes are non-constant.
// A plain declarator's array suffixes are stacked outermost-first on the
// chain (`a[2][3]` -> Array[3] -> Array[2] -> Identifier), the reverse of C's
// derivation order. Suffixes that follow a parenthesized sub-declarator are
// threaded in beneath it instead and are already in order. Only the run at
// the top of the chain can be a stacked one, so only that run is reversed.
static void reverseTopArrayRun(std::vector<DeclaratorPtr> &layers) {
    size_t e = 0;
    while (e < layers.size() && layers[e] && layers[e]->kind == Declarator::Kind::Array) ++e;
    std::reverse(layers.begin(), layers.begin() + e);
}

// #289: the parser builds a compound literal's type name with function layers
// through sizeofAbstractDeclaratorType, which leaves the parameters out. Give
// each function layer its parameter types here, as buildTypeFromDeclaration
// gives a declaration's (a lone `(void)` is none), so that a call through an
// element of `(int (*[2])(int)){ f, g }` is checked and converted against the
// prototype. The type's outermost node is the declarator's outermost layer,
// in the order the parser applied them (the top array run reversed); the walk
// stops at the first node that does not match its layer, so a type the parser
// built some other way is left alone. Only layers without parameters yet are
// filled, so calling this again changes nothing.
static void fillCompoundLiteralFunctionParams(const Semantic &sem, const std::shared_ptr<CompoundLiteral> &cl) {
    if (!cl || !cl->type || !cl->typeName || !cl->typeName->absDecl) return;
    std::vector<DeclaratorPtr> layers;
    for (auto cur = cl->typeName->absDecl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr)
        layers.push_back(cur);
    reverseTopArrayRun(layers);
    TypeNodePtr node = cl->type;
    for (const auto &layer : layers) {
        if (!node || !layer) return;
        if (layer->kind == Declarator::Kind::Pointer && node->kind == TypeNode::Kind::Pointer) {
            node = node->pointee;
        } else if (layer->kind == Declarator::Kind::Array && node->kind == TypeNode::Kind::Array) {
            node = node->element;
        } else if (layer->kind == Declarator::Kind::Function && node->kind == TypeNode::Kind::Function) {
            const auto &fps = layer->function.params;
            if (node->params.empty() && !isLoneVoidParamList(fps)) {
                for (const auto &p : fps) {
                    auto ptn = sem.buildTypeFromDeclaration(p.specifiers, p.declarator, true, nullptr);
                    if (!ptn) ptn = std::make_shared<TypeNode>();
                    node->params.push_back(ptn);
                }
            }
            node = node->element;
        } else {
            return;
        }
    }
}

std::shared_ptr<TypeNode> Semantic::buildTypeFromDeclaration(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl, bool inParamPrototype, bool *outVariablyModified) const {
    auto tn = std::make_shared<TypeNode>();
    bool variablyModified = false;

    // Base type from specs
    if (!specs.typeSpecifiers.empty()) {
        const auto &ts = specs.typeSpecifiers.front();
        switch (ts.kind) {
            case DeclarationSpecifiers::TypeSpecifier::Kind::Simple:
                tn->kind = TypeNode::Kind::Builtin;
                tn->simple = ts.simple;
                tn->memspace = ts.typedefMemspace;   // #336
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion:
                tn->kind = (ts.su && ts.su->kind == StructOrUnionSpecifier::Kind::Struct) ? TypeNode::Kind::Struct : TypeNode::Kind::Union;
                tn->su = ts.su;
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::Enum:
                tn->kind = TypeNode::Kind::Enum;
                tn->text = ts.en && ts.en->name.has_value() ? *ts.en->name : std::string();
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName:
                tn->kind = TypeNode::Kind::Builtin;
                tn->text = ts.text;
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::Atomic:
                tn->kind = TypeNode::Kind::Qualified;
                tn->text = "_Atomic";
                if (ts.atomicInner) {
                    tn->pointee = buildTypeFromDeclaration(*ts.atomicInner, nullptr, inParamPrototype, outVariablyModified);
                }
                break;
            case DeclarationSpecifiers::TypeSpecifier::Kind::Other:
                tn->kind = TypeNode::Kind::Builtin;
                tn->text = ts.text;
                break;
        }
    } else {
        tn->kind = TypeNode::Kind::Builtin;
        // default int: represent as empty simple (fallback)
    }
    if (tn->kind != TypeNode::Kind::Qualified)   // #320 A20
        tn->qual = specs.typeQualFlags
                   | (specs.typeSpecifiers.empty() ? TypeQualifier::None : specs.typeSpecifiers.front().typedefQual);

    // Collect declarator layers (outer->inner) and apply inner-first
    std::vector<DeclaratorPtr> layers;
    DeclaratorPtr cur = decl;
    while (cur) { layers.push_back(cur); if (cur->inner.has_value()) cur = cur->inner.value(); else break; }
    // The parser stacks a plain declarator's array suffixes on top of the
    // chain, so `int a[2][3]` arrives as Array[3] -> Array[2] -> Identifier:
    // rightmost subscript outermost. C wants the leftmost subscript to be the
    // outermost dimension, so that top run is reversed before the inner-first
    // wrapping below (int[2][3] -> array[2] of array[3] of int).
    //
    // Only the run at the top of the chain came from that stacking. Suffixes
    // written after a parenthesized sub-declarator are threaded in beneath it
    // (attachDeclaratorHole), so `char (*p)[2][4]` arrives as Identifier ->
    // Pointer -> Array[2] -> Array[4], already in derivation order. Reversing
    // every run, as this once did, flipped those into `char[4][2]` (#140).
    reverseTopArrayRun(layers);
    // Start from baseType and wrap
    std::shared_ptr<TypeNode> curType = tn;
    for (int i = static_cast<int>(layers.size()) - 1; i >= 0; --i) {
        auto layer = layers[i];
        if (!layer) continue;
        if (layer->kind == Declarator::Kind::Pointer) {
            auto p = std::make_shared<TypeNode>();
            p->kind = TypeNode::Kind::Pointer;
            p->pointee = curType;
            p->ptrQual = layer->ptrQual;
            curType = p;
        } else if (layer->kind == Declarator::Kind::Array) {
            auto a = std::make_shared<TypeNode>();
            a->kind = TypeNode::Kind::Array;
            a->element = curType;
            a->arrayIsStar = layer->array.isStar;
            a->arrayIsStatic = layer->array.isStatic;
            a->arrayQual = layer->array.qual;
            if (layer->array.size.has_value()) a->sizeExpr = layer->array.size.value();
            if (a->arrayIsStar || (a->sizeExpr.has_value() && !ConstExprEvaluator::isIntegerConstantExpr(a->sizeExpr.value()))) {
                if (!inParamPrototype) variablyModified = true;
            }
            curType = a;
        } else if (layer->kind == Declarator::Kind::Function) {
            auto f = std::make_shared<TypeNode>();
            f->kind = TypeNode::Kind::Function;
            // return type is curType
            // represent return type as element (reuse element field)
            f->element = curType;
            f->hasParamTypeList = layer->function.hasParamTypeList;
            f->isVariadic = layer->function.isVariadic;
            // A lone `(void)` parameter list denotes zero parameters — skip it,
            // so the Function type carries no phantom param (which would
            // otherwise surface as a spurious i32 in call_indirect / sizeof).
            const auto& fps = layer->function.params;
            if (!isLoneVoidParamList(fps)) for (const auto &p : fps) {
                // The parameter's type comes from its specifiers whether or
                // not it has a name (6.7.6.3p6): a null declarator is just
                // "no derivation on top of the base type". An unnamed
                // parameter used to get a Builtin node with no specifiers, so
                // `long (*f)(long)` was called with an i32 signature (#146).
                std::shared_ptr<TypeNode> ptn = buildTypeFromDeclaration(p.specifiers, p.declarator, true, nullptr);
                if (!ptn) ptn = std::make_shared<TypeNode>();
                f->params.push_back(ptn);
            }
            curType = f;
        }
    }

    if (outVariablyModified) *outVariablyModified = variablyModified;
    return curType;
}

// Resolve typedef-names by scanning the translation unit and produce a
// canonical type representation string. This recursively expands typedefs
// to their underlying type representations when possible.
std::shared_ptr<TypeNode> Semantic::canonicalTypeRepr(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl) const {
    // Helper: resolve a typedef name to its canonical repr by finding its
    // typedef declaration in the TU. Use `visited` to avoid infinite recursion.
    std::function<std::shared_ptr<TypeNode>(const std::string&, std::unordered_set<std::string>&)> resolveTypedef;
    resolveTypedef = [&](const std::string &td, std::unordered_set<std::string> &visited)->std::shared_ptr<TypeNode> {
        if (visited.count(td)) return nullptr; // cycle -> return null
        visited.insert(td);
        // A block-scope typedef shadows any file-scope one of the same name, so
        // the scope stack is consulted first (innermost out) and only then the
        // TU's externals.
        if (auto local = lookupLocalTypedef(td)) {
            if (local->declarator) return canonicalTypeRepr(local->specifiers, local->declarator);
        }
        if (!tu_) return nullptr;
        for (const auto &ext : tu_->externals) {
            if (!ext) continue;
            if (auto pdecl = std::get_if<DeclarationPtr>(&ext->decl)) {
                if (!*pdecl) continue;
                if ((*pdecl)->specifiers.hasStorage(StorageClass::Typedef) && (*pdecl)->declarator) {
                    std::string dn = declaratorName((*pdecl)->declarator);
                    if (dn == td) {
                        // recursively canonicalize the typedef's underlying type
                        return canonicalTypeRepr((*pdecl)->specifiers, (*pdecl)->declarator);
                    }
                }
            }
        }
        return nullptr;
    };

    // Helper: apply declarator layers (pointer/array/function) onto a base repr
    auto applyDeclaratorLayers = [&](const std::shared_ptr<TypeNode> &base, const DeclaratorPtr &d, bool inParamPrototype, bool *outVM)->std::shared_ptr<TypeNode> {
        std::shared_ptr<TypeNode> cur = base ? base : std::make_shared<TypeNode>();
        bool variablyModified = false;
        std::vector<DeclaratorPtr> layers;
        DeclaratorPtr curd = d;
        while (curd) { layers.push_back(curd); if (curd->inner.has_value()) curd = curd->inner.value(); else break; }
        // Put a plain declarator's stacked array suffixes into derivation
        // order (see the matching comment in buildTypeFromDeclaration).
        reverseTopArrayRun(layers);
        for (int i = static_cast<int>(layers.size()) - 1; i >= 0; --i) {
            auto layer = layers[i];
            if (!layer) continue;
            if (layer->kind == Declarator::Kind::Pointer) {
                auto p = std::make_shared<TypeNode>();
                p->kind = TypeNode::Kind::Pointer;
                p->pointee = cur;
                p->ptrQual = layer->ptrQual;
                cur = p;
            } else if (layer->kind == Declarator::Kind::Array) {
                auto a = std::make_shared<TypeNode>();
                a->kind = TypeNode::Kind::Array;
                a->element = cur;
                a->arrayIsStar = layer->array.isStar;
                a->arrayIsStatic = layer->array.isStatic;
                a->arrayQual = layer->array.qual;
                if (layer->array.size.has_value()) a->sizeExpr = layer->array.size.value();
                if (a->arrayIsStar || (a->sizeExpr.has_value() && !ConstExprEvaluator::isIntegerConstantExpr(a->sizeExpr.value()))) {
                    if (!inParamPrototype) variablyModified = true;
                }
                cur = a;
            } else if (layer->kind == Declarator::Kind::Function) {
                auto f = std::make_shared<TypeNode>();
                f->kind = TypeNode::Kind::Function;
                f->element = cur;
                f->hasParamTypeList = layer->function.hasParamTypeList;
                f->isVariadic = layer->function.isVariadic;
                // `(void)` is zero parameters here as well. This copy of the
                // layer walk lacked the skip buildTypeFromDeclaration has, and
                // it is the copy every declaration with a typedef-named base
                // type goes through (the parser rewrites builtin typedefs to
                // plain specifiers, so `typedef int I; I g(void)` never came
                // here, while `typedef struct S *SP; SP g(void)` always did).
                // The phantom parameter made every call to such a function an
                // "argument count does not match" error and put a spurious
                // i32 into a call_indirect signature (#142).
                if (!isLoneVoidParamList(layer->function.params))
                for (const auto &p : layer->function.params) {
                    // Named or not, the type is the specifiers plus whatever
                    // derivation the declarator adds (#146; see the matching
                    // comment in buildTypeFromDeclaration).
                    std::shared_ptr<TypeNode> ptn = buildTypeFromDeclaration(p.specifiers, p.declarator, true, nullptr);
                    if (!ptn) ptn = std::make_shared<TypeNode>();
                    f->params.push_back(ptn);
                }
                cur = f;
            }
        }
        if (outVM) *outVM = variablyModified;
        return cur;
    };

    // If there is a typedef-name specifier, prefer resolving it structurally
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName) {
            std::shared_ptr<TypeNode> baseType;
            // #295, #302: a name bound to the typedef it denotes where it was
            // written resolves to that typedef, wherever the type is used.
            if (ts.typedefDecl && ts.typedefDecl->declarator) {
                baseType = canonicalTypeRepr(ts.typedefDecl->specifiers, ts.typedefDecl->declarator);
            } else {
                std::unordered_set<std::string> visited;
                baseType = resolveTypedef(ts.text, visited);
            }
            // #320 A20: qualifiers written with the typedef-name qualify the
            // type it denotes (6.7.3p5): a pointer typedef's pointer layer
            // (`const IP` is `int *const`), else the non-pointer base.
            if (baseType && specs.typeQualFlags != TypeQualifier::None) {
                std::function<std::shared_ptr<TypeNode>(const std::shared_ptr<TypeNode> &)> addQual;
                addQual = [&](const std::shared_ptr<TypeNode> &t) -> std::shared_ptr<TypeNode> {
                    if (!t || t->kind == TypeNode::Kind::Function
                        || t->kind == TypeNode::Kind::Qualified) return t;
                    auto c = std::make_shared<TypeNode>(*t);
                    if (c->kind == TypeNode::Kind::Array) c->element = addQual(c->element);
                    else if (c->kind == TypeNode::Kind::Pointer) c->ptrQual |= specs.typeQualFlags;
                    else c->qual |= specs.typeQualFlags;
                    return c;
                };
                baseType = addQual(baseType);
            }
            bool vm = false;
            auto applied = applyDeclaratorLayers(baseType, decl, false, &vm);
            return applied;
        }
    }

    // Fallback: build structured type from specs+decl
    return buildTypeFromDeclaration(specs, decl, false, nullptr);
}

std::shared_ptr<TypeNode> Semantic::resolveTypeNameTypedefs(const std::shared_ptr<TypeNode> &t) const {
    if (!t) return t;
    if (t->kind == TypeNode::Kind::Builtin && t->simple.empty() && !t->text.empty()) {
        DeclarationSpecifiers specs;
        DeclarationSpecifiers::TypeSpecifier ts;
        ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName;
        ts.text = t->text;
        specs.typeSpecifiers.push_back(ts);
        auto r = canonicalTypeRepr(specs, nullptr);
        // Not a typedef-name: canonicalTypeRepr gives an empty node.
        if (!r || (r->kind == TypeNode::Kind::Builtin && r->simple.empty() && r->text.empty())) return t;
        return r;
    }
    if ((t->kind == TypeNode::Kind::Pointer && t->pointee) || (t->kind == TypeNode::Kind::Array && t->element)) {
        auto &inner = t->kind == TypeNode::Kind::Pointer ? t->pointee : t->element;
        auto resolved = resolveTypeNameTypedefs(inner);
        if (resolved == inner) return t;
        auto copy = std::make_shared<TypeNode>(*t);
        (t->kind == TypeNode::Kind::Pointer ? copy->pointee : copy->element) = resolved;
        return copy;
    }
    return t;
}

std::shared_ptr<TypeNode> Semantic::functionReturnType(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl) const {
    auto full = canonicalTypeRepr(specs, decl);
    if (!full || full->kind != TypeNode::Kind::Function) return nullptr;
    return full->element;
}

bool Semantic::specifiersNameFunctionType(const DeclarationSpecifiers &specs) const {
    // Only a typedef-name can make a specifier-list name a function type; the
    // keyword type-specifiers all name object types. Bail out early so the
    // common case costs no TU walk.
    bool hasTypedefName = false;
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName) { hasTypedefName = true; break; }
    }
    if (!hasTypedefName) return false;
    // A null declarator applies no derivation layers, so this resolves the
    // typedef-name to the type the specifiers alone name.
    auto base = canonicalTypeRepr(specs, nullptr);
    return base && base->kind == TypeNode::Kind::Function;
}

// #254: 6.7.3p2, "Types other than pointer types whose referenced type is an
// object type shall not be restrict-qualified." This reports the pointers whose
// referenced type is a function type (the other half, restrict on a
// non-pointer, is diagnoseRestrictNonPointer, #260/#266).
static void reportRestrictFunctionPointer(const SourceSpan &at, std::vector<wvmcc::Diagnostic> &diagnostics) {
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = "pointer to function type may not be 'restrict' qualified";
    diag.span = at;
    diagnostics.push_back(std::move(diag));
}

void Semantic::diagnoseRestrictFunctionPointerLayers(const DeclaratorPtr &decl, bool baseIsFunction,
                                                     std::vector<wvmcc::Diagnostic> &diagnostics) const {
    // The layers in the order buildTypeFromDeclaration applies them (innermost
    // derivation last in `layers`, applied first). A Pointer layer refers to
    // the type built so far: a function type exactly when the layer applied
    // just before it is a Function layer, or, with none applied yet, when the
    // base type is a function type.
    std::vector<DeclaratorPtr> layers;
    for (DeclaratorPtr cur = decl; cur; cur = cur->inner.has_value() ? cur->inner.value() : nullptr)
        layers.push_back(cur);
    reverseTopArrayRun(layers);
    bool refersToFunction = baseIsFunction;
    for (int i = static_cast<int>(layers.size()) - 1; i >= 0; --i) {
        const auto &layer = layers[i];
        if (!layer) continue;
        if (layer->kind == Declarator::Kind::Pointer) {
            if (refersToFunction && hasTypeQual(layer->ptrQual, TypeQualifier::Restrict))
                reportRestrictFunctionPointer(layer->starSpan ? *layer->starSpan : layer->span, diagnostics);
            refersToFunction = false;
        } else if (layer->kind == Declarator::Kind::Array) {
            refersToFunction = false;
        } else if (layer->kind == Declarator::Kind::Function) {
            for (const auto &p : layer->function.params) {
                diagnoseRestrictNonPointer(p.specifiers, diagnostics);   // #260
                diagnoseRestrictFunctionPointer(p.specifiers, p.declarator, diagnostics);
            }
            refersToFunction = true;
        }
    }
}

void Semantic::diagnoseRestrictFunctionPointer(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl,
                                               std::vector<wvmcc::Diagnostic> &diagnostics) const {
    // `restrict FP q;` with `typedef int (*FP)(int);`: the specifiers' restrict
    // qualifies FP itself, a pointer to a function type.
    if (specs.hasTypeQual(TypeQualifier::Restrict)) {
        bool hasTypedefName = false;
        for (const auto &ts : specs.typeSpecifiers)
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName) { hasTypedefName = true; break; }
        if (hasTypedefName) {
            auto base = canonicalTypeRepr(specs, nullptr);
            while (base && base->kind == TypeNode::Kind::Qualified) base = base->pointee;
            if (base && base->kind == TypeNode::Kind::Pointer) {
                auto to = base->pointee;
                while (to && to->kind == TypeNode::Kind::Qualified) to = to->pointee;
                if (to && to->kind == TypeNode::Kind::Function)
                    reportRestrictFunctionPointer(specs.restrictSpan ? *specs.restrictSpan
                                                                     : (decl ? decl->span : SourceSpan{}),
                                                  diagnostics);
            }
        }
    }
    diagnoseRestrictFunctionPointerLayers(decl, specifiersNameFunctionType(specs), diagnostics);
}

void Semantic::diagnoseRestrictNonPointer(const DeclarationSpecifiers &specs,
                                          std::vector<wvmcc::Diagnostic> &diagnostics) const {
    // `int restrict x;`, `restrict int *p;`, `restrict I x;` with
    // `typedef int I;`: the specifiers' restrict qualifies the type they name
    // (a null declarator applies no derivations), whatever the declarator then
    // derives from it. `restrict IP pa[3];` with `typedef int *IP;` is valid.
    if (!specs.hasTypeQual(TypeQualifier::Restrict)) return;
    auto base = canonicalTypeRepr(specs, nullptr);
    while (base && base->kind == TypeNode::Kind::Qualified) base = base->pointee;
    if (!base || base->kind == TypeNode::Kind::Pointer) return;
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = "restrict requires a pointer type";
    diag.span = specs.restrictSpan ? *specs.restrictSpan : SourceSpan{};
    diagnostics.push_back(std::move(diag));
}

void Semantic::onTypeName(const std::shared_ptr<TypeNameDecl> &tn) {
    if (!tn || !curDiagnostics) return;
    // #332: 6.7.2p2, a type name has at least one type specifier; C17 has no
    // implicit int.
    if (tn->specs.typeSpecifiers.empty()) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "type specifier missing in declaration (no implicit int in C17)";
        diag.span = tn->span.value_or(wvmcc::SourceSpan{});
        curDiagnostics->push_back(std::move(diag));
    }
    checkDeclaratorParamBounds(tn->absDecl);   // #296 (D6)
    if (functionDepth > 0) {   // #324
        visitOwnArrayBounds(tn->absDecl);
        for (const auto &dim : tn->arrayDims)
            if (dim) traverseExpr(dim);
    }
    // The leading pointers (`(F * restrict)`) derive from the specifiers' type
    // in order, so only the first can refer to a function type; a
    // parenthesized abstract declarator then derives from the result.
    const bool specsNameFunction = specifiersNameFunctionType(tn->specs);
    if (!tn->leadingPointers.empty() && specsNameFunction
        && hasTypeQual(tn->leadingPointers.front().first, TypeQualifier::Restrict))
        reportRestrictFunctionPointer(tn->leadingPointers.front().second, *curDiagnostics);
    // The specifier form, then the abstract declarator's layers (its base is
    // a pointer, so not a function type, when there are leading pointers).
    diagnoseRestrictNonPointer(tn->specs, *curDiagnostics);   // #260
    if (!tn->leadingPointers.empty()) {
        diagnoseRestrictFunctionPointer(tn->specs, nullptr, *curDiagnostics);
        diagnoseRestrictFunctionPointerLayers(tn->absDecl, false, *curDiagnostics);
    } else {
        diagnoseRestrictFunctionPointer(tn->specs, tn->absDecl, *curDiagnostics);
    }
}

void Semantic::recordDef(const std::string &name, const wvmcc::SourceSpan &span) {
    if (name.empty()) return;
    defCount[name]++;
    if (firstDefSpan.find(name) == firstDefSpan.end()) firstDefSpan[name] = span;
}

// ASTVisitor hooks overridden by Semantic
void Semantic::recordEnumerators(const DeclarationSpecifiers &specs, std::unordered_set<std::string> &into) {
    for (const auto &ts : specs.typeSpecifiers)
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum && ts.en && ts.en->hasBody)
            for (const auto &e : ts.en->enumerators) into.insert(e.name);
}

void Semantic::onIdent(const ASTVisitor::IdentifierExprPtr &id) {
    if (!id) return;
    if (id->name.empty()) return;
    // #27: a use that resolves to a block-scope object (local, parameter) does
    // not need an external definition — recording it here made the end-of-TU
    // "no external definition" warning fire on virtually every function.
    if (lookupLocal(id->name)) return;
    // #221: a file-scope name is in scope only after its declarator (6.2.1p7);
    // the end-of-TU pass reports this use if the name is declared later.
    if (!fileScopeDeclaredSoFar_.count(id->name) && !blockEnumeratorsSoFar_.count(id->name)
        && !blockLinkageNames_.count(id->name))
        usesBeforeDeclaration_.push_back({id->name, id->span});
    usedNames.emplace(id->name, id->span);
    // 6.9p3 counts a use only in an evaluated expression; a `sizeof` operand
    // is unevaluated, so `sizeof(&f)` does not require f to be defined.
    if (sizeofOperandDepth == 0) evaluatedUses.emplace(id->name, id->span);
}

// Reports an error for a variably modified layer of a declarator's own chain
// (D1). `allowObjectLayers` keeps the file-scope path's own diagnostic for
// those layers (that path already rejects them, 6.7.6.2p2). #296: the layers
// of a function declarator's parameters are not looked into.
void Semantic::diagnoseVMDeclarator(const DeclaratorPtr &decl, bool allowObjectLayers) {
    if (!curDiagnostics || !decl) return;
    auto bad = ConstExprEvaluator::findVariablyModifiedLayer(decl);
    if (!bad || (!bad->inParam && allowObjectLayers)) return;
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = ConstExprEvaluator::kVMTypeNotSupported;
    const auto &l = bad->layer;
    diag.span = (l->array.size.has_value() && *l->array.size) ? (*l->array.size)->span : decl->span;
    curDiagnostics->push_back(std::move(diag));
}

bool Semantic::diagnoseStarLayer(const DeclaratorPtr &decl) {
    auto star = ConstExprEvaluator::findStarLayer(decl);
    if (!star) return false;
    if (curDiagnostics) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = ConstExprEvaluator::kStarOutsidePrototype;
        diag.span = star->starSpan ? *star->starSpan : decl->span;
        curDiagnostics->push_back(std::move(diag));
    }
    return true;
}

namespace {
// #296 (D6): a bound whose type is positively not an integer type (6.7.6.2p1):
// a floating type, a pointer, or an aggregate. An unresolved type is not.
bool boundTypeIsNotInteger(const std::shared_ptr<TypeNode> &t0) {
    auto t = t0;
    while (t && t->kind == TypeNode::Kind::Qualified) t = t->pointee;
    if (!t) return false;
    switch (t->kind) {
        case TypeNode::Kind::Builtin: {
            const int k = tcArithKind(t);
            return k == 2 || k == 3;   // double (and long double), float
        }
        case TypeNode::Kind::Pointer:
        case TypeNode::Kind::Array:
        case TypeNode::Kind::Function:
        case TypeNode::Kind::Struct:
        case TypeNode::Kind::Union:
            return true;
        default:
            return false;
    }
}
}

// #296 (D6): a bound of a parameter is checked like an expression in the
// scope it appears in: its identifiers are declared (6.5.1p2), and its type
// is an integer type (6.7.6.2p1). A bound in a prototype is not evaluated
// (6.7.6.2p5), so its uses are recorded as a `sizeof` operand's are.
void Semantic::checkParamBound(const ExprPtr &bound, bool evaluated) {
    if (!bound) return;
    if (!evaluated) ++sizeofOperandDepth;
    traverseFullExpr(bound);
    if (!evaluated) --sizeofOperandDepth;
    if (!curDiagnostics) return;
    if (boundTypeIsNotInteger(typeOfExpr(bound).type)) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "size of array has non-integer type (C17 6.7.6.2p1)";
        diag.span = bound->span;
        curDiagnostics->push_back(std::move(diag));
    }
}

// #296 (D6): the bounds #296 newly accepts or evaluates. In each parameter,
// every bound below the outermost layer that is not an integer constant
// expression; in a definition also the outermost bound of a parameter whose
// adjusted type is variably modified, which is evaluated on entry (D2). The
// earlier parameters are in scope (6.2.1p4); a parameter list nested in a
// parameter is a prototype.
void Semantic::checkParamBounds(const std::vector<Parameter> &params, bool isDefinition) {
    localScopes.emplace_back();
    localTypedefs.emplace_back();
    for (const auto &p : params) {
        if (!p.declarator) continue;
        std::vector<DeclaratorPtr> layers;
        for (auto cur = p.declarator; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) layers.push_back(cur);
        size_t e = 0;
        while (e < layers.size() && layers[e] && layers[e]->kind == Declarator::Kind::Array) ++e;
        std::reverse(layers.begin(), layers.begin() + e);
        auto type = canonicalTypeRepr(p.specifiers, p.declarator);
        bool sawDerived = false;
        for (const auto &l : layers) {
            if (!l) continue;
            if (l->kind != Declarator::Kind::Pointer && l->kind != Declarator::Kind::Array
                && l->kind != Declarator::Kind::Function) continue;
            const bool outermost = !sawDerived;
            sawDerived = true;
            if (l->kind == Declarator::Kind::Function) {
                checkParamBounds(l->function.params, false);
                continue;
            }
            if (l->kind != Declarator::Kind::Array || !l->array.size.has_value() || !*l->array.size) continue;
            const auto &bound = *l->array.size;
            if (outermost) {
                auto t = type;
                while (t && t->kind == TypeNode::Kind::Qualified) t = t->pointee;
                if (isDefinition && t && t->kind == TypeNode::Kind::Array
                    && ConstExprEvaluator::isVmType(t->element))
                    checkParamBound(bound, true);
            } else if (!ConstExprEvaluator::isIntegerConstantExpr(bound)) {
                checkParamBound(bound, isDefinition);
            }
        }
        std::string pn = declaratorName(p.declarator);
        if (!pn.empty()) {
            LocalSym sym;
            sym.type = type;
            sym.span = p.declarator->span;
            localScopes.back()[pn] = sym;
        }
    }
    localTypedefs.pop_back();
    localScopes.pop_back();
}

// Every parameter list of a function declarator in `decl`'s own chain.
void Semantic::checkDeclaratorParamBounds(const DeclaratorPtr &decl) {
    for (auto cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr)
        if (cur->kind == Declarator::Kind::Function) checkParamBounds(cur->function.params, false);
}

// #324: a block-scope declarator's or type name's array bounds are expressions
// (6.7.6.2p1) whose identifiers must be declared (6.5.1p2). No visitor walked
// them, so `int a[undeclared];` reached codegen. A parameter list's bounds are
// checkParamBounds' (#296); a function layer's parameters are not looked into.
void Semantic::visitOwnArrayBounds(const DeclaratorPtr &decl) {
    for (auto cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind == Declarator::Kind::Array && cur->array.size.has_value() && *cur->array.size)
            traverseExpr(*cur->array.size);
    }
}

// #293: a block-scope VLA shall have no static or thread storage duration and
// no linkage (6.7.6.2p2), and cannot be initialized (6.7.9p3). Reported at the
// declared identifier, one error per declaration.
void Semantic::diagnoseBlockScopeVLA(const DeclarationPtr &d) {
    if (!curDiagnostics || !d || !d->declarator) return;
    const char *msg = nullptr;
    if (d->specifiers.hasStorage(StorageClass::Static) || d->specifiers.hasStorage(StorageClass::ThreadLocal))
        msg = "variable length array cannot have static or thread storage duration (C17 6.7.6.2p2)";
    else if (d->specifiers.hasStorage(StorageClass::Extern))
        msg = "variable length array cannot have linkage (C17 6.7.6.2p2)";
    else if (d->initializer.has_value())
        msg = "variable length array cannot be initialized (C17 6.7.9p3)";
    if (!msg) return;
    DeclaratorPtr id = d->declarator;
    while (id && id->kind != Declarator::Kind::Identifier && id->inner.has_value())
        id = id->inner.value();
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = msg;
    diag.span = (id && id->kind == Declarator::Kind::Identifier && id->nameSpan)
        ? *id->nameSpan : d->declarator->span;
    curDiagnostics->push_back(std::move(diag));
}

// #295: whether a block-scope object declarator has a variably modified type
// that is not a VLA type and that wvmcc supports: a variable bound, no `[*]`,
// and not a function declarator.
bool Semantic::isBlockScopeVMObject(const DeclaratorPtr &decl) const {
    if (!decl || isFunctionDeclarator(decl)) return false;
    auto bad = ConstExprEvaluator::findVariablyModifiedLayer(decl);
    if (!bad || bad->inParam) return false;
    return !ConstExprEvaluator::findStarLayer(decl);
}

// #295: an object with a variably modified type has no linkage (6.7.6.2p2);
// reported at the declared identifier, as for a VLA (diagnoseBlockScopeVLA).
void Semantic::diagnoseBlockScopeVM(const DeclarationPtr &d) {
    if (!curDiagnostics || !d || !d->declarator) return;
    if (!d->specifiers.hasStorage(StorageClass::Extern)) return;
    DeclaratorPtr id = d->declarator;
    while (id && id->kind != Declarator::Kind::Identifier && id->inner.has_value())
        id = id->inner.value();
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = "object with variably modified type cannot have linkage (C17 6.7.6.2p2)";
    diag.span = (id && id->kind == Declarator::Kind::Identifier && id->nameSpan)
        ? *id->nameSpan : d->declarator->span;
    curDiagnostics->push_back(std::move(diag));
}

void Semantic::onFunctionDef(const FunctionDefPtr &f) {
    if (!f) return;
    // #221: the function's name is in scope from its declarator on, so in its
    // own body too (visited after this hook).
    if (f->declarator) fileScopeDeclaredSoFar_.insert(declaratorName(f->declarator));
    recordEnumerators(f->specifiers, fileScopeDeclaredSoFar_);
    // D1 applies to a definition's return type as to a prototype's (#173).
    if (!diagnoseStarLayer(f->declarator)) diagnoseVMDeclarator(f->declarator, false);
    // #296 (D7): `[*]` at any layer of a definition's parameter. A parameter
    // list nested in a parameter is a prototype, where `[*]` is allowed. A
    // variably modified parameter is supported: its bounds are evaluated on
    // entry (FunctionCodegen, D2).
    for (const auto &p : f->params) diagnoseStarLayer(p.declarator);
    // #296 (D6): the definition's own parameter list is the function layer
    // nearest the identifier; any other in its declarator is a prototype.
    {
        DeclaratorPtr own;
        for (auto cur = f->declarator; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr)
            if (cur->kind == Declarator::Kind::Function) own = cur;
        for (auto cur = f->declarator; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr)
            if (cur->kind == Declarator::Kind::Function && cur != own) checkParamBounds(cur->function.params, false);
        checkParamBounds(f->params, true);
    }
    if (f->declarator) {
        // check compatibility with prior declarations
        std::string name = declaratorName(f->declarator);
        // 6.7.4p4: a function specifier (inline / _Noreturn) shall not appear in
        // a declaration of main.
        if (name == "main"
            && f->specifiers.funcSpecFlags != FunctionSpecifier::None
            && curDiagnostics) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "function specifier may not appear on 'main'";
            diag.span = f->declarator->span;
            curDiagnostics->push_back(std::move(diag));
        }
        // 6.9.1p5: in a function *definition*, each parameter shall be named —
        // except the lone `(void)` list, which denotes zero parameters.
        if (curDiagnostics && !f->params.empty()) {
            const auto &fps = f->params;
            if (!isLoneVoidParamList(fps)) {
                for (const auto &p : fps) {
                    std::string pn = p.declarator ? declaratorName(p.declarator) : std::string();
                    if (pn.empty()) {
                        Diagnostic diag;
                        diag.severity = Diagnostic::Severity::Error;
                        diag.message = "parameter name omitted in function definition";
                        diag.span = f->declarator->span;
                        curDiagnostics->push_back(std::move(diag));
                        break;   // one diagnostic suffices
                    }
                }
            }
        }
        DeclarationPtr fake = std::make_shared<Declaration>();
        fake->specifiers = f->specifiers;
        fake->declarator = f->declarator;
        fake->initializer = std::nullopt;
        std::string sig = signatureForDeclaration(fake);
        // build canonical type representation and compare if available
        bool vm = false;
        auto tn = buildTypeFromDeclaration(f->specifiers, f->declarator, false, &vm);
        auto typeNode = tn;
        auto canonRepr = canonicalTypeRepr(f->specifiers, f->declarator);
        auto it = declaredSignatures.find(name);
            if (it != declaredSignatures.end() && it->second != sig && curDiagnostics) {
            std::string prev = it->second;
            int prevLine = -1;
            auto itspan = declaredSignatureSpan.find(name);
            if (itspan != declaredSignatureSpan.end()) prevLine = itspan->second.begin.line;
            auto itype = declaredTypeRepr.find(name);
            bool typesCompatible = itype != declaredTypeRepr.end()
                && redeclTypesCompatible(itype->second, canonRepr);
            // Qualifier-only differences first (redeclTypesCompatible ignores
            // top-level qualifiers, so it must not mask a qualifier mismatch).
            if (stripQualParts(prev) == stripQualParts(sig)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "incompatible declaration for '" + name + "': qualifiers differ" + (prevLine>0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
                diag.span = f->declarator->span;
                curDiagnostics->push_back(std::move(diag));
            } else if (typesCompatible) {
                // Signature strings differ but the types are compatible — e.g. a
                // prototyped definition completing an unprototyped declaration
                // `int f();` (C 6.2.7, 6.7.6.3p14). Adopt the prototyped form.
                if (canonRepr && canonRepr->kind == TypeNode::Kind::Function
                    && canonRepr->hasParamTypeList) {
                    declaredSignatures[name] = sig;
                    if (f->declarator) declaredSignatureSpan[name] = f->declarator->span;
                    declaredTypeRepr[name] = canonRepr;
                }
            } else if (itype != declaredTypeRepr.end()) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "incompatible declaration for '" + name + "': type mismatch" + (prevLine > 0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
                    diag.span = f->declarator->span;
                    curDiagnostics->push_back(std::move(diag));
            } else {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "incompatible declaration for '" + name + "'" + (prevLine>0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
                    diag.span = f->declarator->span;
                    curDiagnostics->push_back(std::move(diag));
            }
        } else if (auto itype = declaredTypeRepr.find(name);
                   it != declaredSignatures.end() && curDiagnostics
                   && itype != declaredTypeRepr.end() && itype->second && canonRepr
                   && itype->second->kind == TypeNode::Kind::Function
                   && canonRepr->kind == TypeNode::Kind::Function
                   && functionTypesPositivelyIncompatible(*this, itype->second, canonRepr,
                          oldStyleDefinitionInvolved(tu_, name, f->declarator))) {
            // #193: the signature strings agree (they record the number of
            // parameters, not their types), but the function types are not
            // compatible (6.7p4, 6.7.6.3p15).
            int prevLine = -1;
            auto itspan = declaredSignatureSpan.find(name);
            if (itspan != declaredSignatureSpan.end()) prevLine = itspan->second.begin.line;
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "incompatible declaration for '" + name + "': type mismatch" + (prevLine > 0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
            diag.span = f->declarator->span;
            curDiagnostics->push_back(std::move(diag));
        } else {
            declaredSignatures[name] = sig;
            if (f->declarator) declaredSignatureSpan.emplace(name, f->declarator->span);
            if (canonRepr) declaredTypeRepr[name] = canonRepr;
        }
        if (!f->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)) recordDef(name, f->declarator->span);
        // Record file-scope function definition info for function-specifier rules
        if (functionDepth == 0) {
            auto &info = functionDecls[name];
            info.hasDef = true;
            info.declaresFunctionType = true;
            if (f->specifiers.hasFuncSpec(FunctionSpecifier::Inline)) info.defIsInline = true;
            if (f->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) info.externDecls++;
            if (f->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)) info.staticDecls++;
        }
    }
}

static void recordInitSizeofValues(const InitializerPtr &init);   // #246, defined below

// #259: exprIsStaticInitConstant's classes (6.6p7-9) for the initializer of a
// block-scope static or _Thread_local scalar. A name may denote an automatic
// object here, so a name and an `&` operand are judged by the storage of what
// they denote, and a block-scope compound literal (automatic, 6.5.2.5p5) is
// not constant. Whether the value can be encoded at compile time does not
// matter: a constant wvmcc cannot encode is still initialized at run time.
// On false, `culprit` is what host cc reports: the operation that is not
// constant (an operator or a type-changing cast), seen through parentheses
// and casts to the operand's own type.
bool Semantic::exprIsBlockStaticInitConstant(const ExprPtr &e, ExprPtr &culprit) const {
    auto fail = [&](const ExprPtr &x) { culprit = x; return false; };
    if (!e) return false;
    if (e->kind == Expr::Kind::String || e->kind == Expr::Kind::Float) return true;
    if (ConstExprEvaluator::isIntegerConstantExpr(e)) return true;
    ExprPtr inner;
    switch (e->kind) {
    case Expr::Kind::Ident: {
        const auto &name = std::static_pointer_cast<IdentifierExpr>(e)->name;
        if (auto ls = lookupLocal(name)) {
            // An array of static storage duration decays to an address
            // constant; an object's value is never a constant.
            auto t = unqualified(ls->type);
            return ls->staticStorage && t && t->kind == TypeNode::Kind::Array ? true : fail(e);
        }
        if (enumeratorNames_.count(name)) return true;   // not folded at block scope when file-scope
        if ((addressConstantNames_.count(name) || blockExternAddressNames_.count(name))
            && !fileScopeThreadLocalNames_.count(name))   // a thread-local array: thread storage
            return true;
        return fail(e);
    }
    case Expr::Kind::Cast: {
        auto ce = std::static_pointer_cast<CastExpr>(e);
        if (exprIsBlockStaticInitConstant(ce->expr, inner)) {
            // #280: a cast to an arithmetic type needs an arithmetic constant
            // operand (6.6p8), so in `(long)&obj` the cast is what is not
            // constant.
            if (castIsToPointer(e) || exprIsArithmeticConstant(ce->expr)) return true;
            return fail(e);
        }
        // A cast to the operand's own type changes nothing; host cc then
        // reports what is inside it.
        auto from = unqualified(typeOfExpr(ce->expr).type);
        auto to = unqualified(resolveTypeNameTypedefs(ce->type));
        if (from && to && inner && typeNodesEqual(from, to)) { culprit = inner; return false; }
        return fail(e);
    }
    case Expr::Kind::Unary: {
        auto ue = std::static_pointer_cast<UnaryExpr>(e);
        if (ue->op == "&") return blockAddressConstantOperand(ue->rhs) ? true : fail(e);
        if (ue->op == "+" || ue->op == "-" || ue->op == "~" || ue->op == "!")
            return exprIsBlockStaticInitConstant(ue->rhs, inner) ? true : fail(e);
        return fail(e);
    }
    case Expr::Kind::Binary: {
        auto be = std::static_pointer_cast<BinaryExpr>(e);
        if (be->op != "," && exprIsBlockStaticInitConstant(be->lhs, inner)
            && exprIsBlockStaticInitConstant(be->rhs, inner))
            return true;
        return fail(e);
    }
    case Expr::Kind::Ternary: {
        auto te = std::static_pointer_cast<TernaryExpr>(e);
        if (exprIsBlockStaticInitConstant(te->cond, inner)
            && exprIsBlockStaticInitConstant(te->thenExpr, inner)
            && exprIsBlockStaticInitConstant(te->elseExpr, inner))
            return true;
        return fail(e);
    }
    case Expr::Kind::Sizeof:
    case Expr::Kind::AlignOf:
        return true;
    default:
        return fail(e);   // calls, member and element values, compound literals, ...
    }
}

bool Semantic::blockAddressConstantOperand(const ExprPtr &lv) const {
    if (!lv) return false;
    switch (lv->kind) {
    case Expr::Kind::String:
        return true;
    case Expr::Kind::Ident: {
        const auto &name = std::static_pointer_cast<IdentifierExpr>(lv)->name;
        if (auto ls = lookupLocal(name)) return ls->staticStorage;
        // A file-scope object or function, or a block-scope extern; a
        // file-scope _Thread_local object has thread storage duration.
        return !fileScopeThreadLocalNames_.count(name);
    }
    case Expr::Kind::Member: {
        auto me = std::static_pointer_cast<MemberExpr>(lv);
        return !me->isArrow && blockAddressConstantOperand(me->base);
    }
    case Expr::Kind::Index: {
        // An element of an array object (not through a pointer's value) at a
        // constant index.
        auto ie = std::static_pointer_cast<IndexExpr>(lv);
        auto bt = unqualified(typeOfExpr(ie->base).type);
        return bt && bt->kind == TypeNode::Kind::Array
            && ConstExprEvaluator::isIntegerConstantExpr(ie->index)
            && blockAddressConstantOperand(ie->base);
    }
    default:
        return false;   // `*p`, `p->m`, a block-scope compound literal, ...
    }
}

// #259: where host cc reports a non-constant subexpression: a binary
// operation at its operator, a compound literal at its `(`, anything else at
// its start.
static wvmcc::SourceSpan blockInitCulpritSpan(const ExprPtr &c) {
    if (c->kind == Expr::Kind::Binary) {
        auto be = std::static_pointer_cast<BinaryExpr>(c);
        if (be->opSpan.begin.line > 0) return be->opSpan;
    }
    if (c->kind == Expr::Kind::CompoundLiteral) {
        auto cl = std::static_pointer_cast<CompoundLiteral>(c);
        if (cl->lparenSpan.begin.line > 0) return cl->lparenSpan;
    }
    return c->span;
}

bool Semantic::addressOperandIsThreadLocal(const ExprPtr &lv) const {
    ExprPtr base = lv;
    while (base) {
        if (base->kind == Expr::Kind::Member) {
            auto me = std::static_pointer_cast<MemberExpr>(base);
            if (me->isArrow) return false;   // `&p->m`: through a pointer's value
            base = me->base;
        } else if (base->kind == Expr::Kind::Index) {
            base = std::static_pointer_cast<IndexExpr>(base)->base;
        } else {
            break;
        }
    }
    return base && base->kind == Expr::Kind::Ident
        && fileScopeThreadLocalNames_.count(std::static_pointer_cast<IdentifierExpr>(base)->name) != 0;
}

// The classification is exprIsStaticInitConstant's; this only picks what host
// cc reports in a file-scope initializer: the expression itself, except that a
// cast to its operand's own type changes nothing, so host cc reports inside it.
ExprPtr Semantic::staticInitCulprit(const ExprPtr &e) const {
    if (!e || exprIsStaticInitConstant(e)) return nullptr;
    if (e->kind == Expr::Kind::Cast) {
        auto ce = std::static_pointer_cast<CastExpr>(e);
        const bool operandFails = castIsToPointer(e) ? !exprIsStaticInitConstant(ce->expr)
                                                     : !exprIsArithmeticConstant(ce->expr);
        if (operandFails) {
            auto from = unqualified(typeOfExpr(ce->expr).type);
            auto to = unqualified(resolveTypeNameTypedefs(ce->type));
            if (from && to && typeNodesEqual(from, to)) {
                if (auto inner = staticInitCulprit(ce->expr)) return inner;
            }
        }
    }
    return e;
}

bool Semantic::initializerCulprit(const InitializerPtr &init, ExprPtr &culprit) const {
    if (!init) return false;
    if (init->kind == Initializer::Kind::Expr) {
        if (!init->expr) return false;
        if (exprIsStaticInitConstant(init->expr)) return true;
        culprit = staticInitCulprit(init->expr);
        return false;
    }
    for (const auto &cl : init->clauses) {
        if (!cl.init || !initializerCulprit(cl.init, culprit)) return false;
        for (const auto &d : cl.designators) {
            if (d.kind == Designator::Kind::Index
                && (!d.index || !ConstExprEvaluator::isIntegerConstantExpr(*d.index)))
                return false;
        }
    }
    return true;
}

// A member's value at the member name; otherwise as blockInitCulpritSpan (#259).
// A member array that decays is reported at its start. (The member is looked
// up by its declarator: typeOfExpr gives no type for an array member.) Used for
// file-scope initializers (#270) and, at block scope, for a static's unbraced
// value and its braced aggregate elements (#273).
wvmcc::SourceSpan Semantic::fileInitCulpritSpan(const ExprPtr &c) const {
    if (c->kind == Expr::Kind::Member) {
        auto me = std::static_pointer_cast<MemberExpr>(c);
        auto bt = unqualified(typeOfExpr(me->base).type);
        if (me->isArrow && bt && bt->kind == TypeNode::Kind::Pointer) bt = unqualified(bt->pointee);
        bool memberIsArray = false;
        if (bt && bt->su) {
            for (const auto &m : bt->su->members)
                for (const auto &sd : m.declarators)
                    if (sd.declarator && declaratorName(sd.declarator) == me->member)
                        memberIsArray = sd.declarator->kind == Declarator::Kind::Array;
        }
        if (me->memberSpan.begin.line > 0 && !memberIsArray) return me->memberSpan;
    }
    return blockInitCulpritSpan(c);
}

// #323: the placement attribute wvmcc_memidx(N) puts a file-scope object in
// linear memory N. ModuleCodegen places it; whether it is accepted is
// decided here: the index is 2..14 (0 is the default memory, 1 the shadow
// stack, 15 the function-pointer tag), and a block-scope declaration may not
// carry it at all. As in ModuleCodegen, a function declaration and a typedef
// are not objects and are left alone.
// #333: wvmcc_memspace(N) -------------------------------------------------------

std::optional<int> Semantic::memspaceOfType(const std::shared_ptr<TypeNode> &tIn, int depth) const {
    if (!tIn || depth > 32) return std::nullopt;
    auto t = resolveTypeNameTypedefs(tIn);
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    if (!t) return std::nullopt;
    if (t->kind == TypeNode::Kind::Array) return memspaceOfType(t->element, depth + 1);
    if (t->kind == TypeNode::Kind::Builtin) return t->memspace;   // #336: a claimed scalar typedef
    if (t->kind != TypeNode::Kind::Struct && t->kind != TypeNode::Kind::Union) return std::nullopt;
    if (!t->su) return std::nullopt;
    if (t->su->memspace) return *t->su->memspace;
    if (!t->su->hasBody) return std::nullopt;
    std::optional<int> claim;
    auto merge = [&](std::optional<int> c) {
        if (!c || (claim && *claim < 0)) return;
        if (*c < 0 || (claim && *claim != *c)) { claim = -1; return; }
        claim = c;
    };
    for (const auto &m : t->su->members) {
        if (m.declarators.empty()) {
            // An anonymous struct or union member embeds that type directly.
            for (const auto &ts : m.specifiers.typeSpecifiers) {
                if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion || !ts.su) continue;
                auto inner = make_ast<TypeNode>();
                inner->kind = ts.su->kind == StructOrUnionSpecifier::Kind::Struct ? TypeNode::Kind::Struct
                                                                                   : TypeNode::Kind::Union;
                inner->su = ts.su;
                merge(memspaceOfType(inner, depth + 1));
            }
            continue;
        }
        for (const auto &sd : m.declarators) {
            if (!sd.declarator) continue;
            merge(memspaceOfType(canonicalTypeRepr(m.specifiers, sd.declarator), depth + 1));
        }
    }
    return claim;
}

void Semantic::checkMemspaceMembers(const DeclarationSpecifiers &specs,
                                    std::vector<wvmcc::Diagnostic> &diagnostics) const {
    std::function<void(const std::shared_ptr<StructOrUnionSpecifier> &, const wvmcc::SourceSpan &, int)> visit;
    visit = [&](const std::shared_ptr<StructOrUnionSpecifier> &su, const wvmcc::SourceSpan &at, int depth) {
        if (!su || !su->hasBody || depth > 32) return;
        auto self = make_ast<TypeNode>();
        self->kind = su->kind == StructOrUnionSpecifier::Kind::Struct ? TypeNode::Kind::Struct : TypeNode::Kind::Union;
        self->su = su;
        const char *kw = su->kind == StructOrUnionSpecifier::Kind::Struct ? "struct" : "union";
        const std::string name = su->name ? std::string(kw) + " '" + *su->name + "'" : std::string("an unnamed ") + kw;
        auto report = [&](const std::string &msg, const std::optional<wvmcc::SourceSpan> &span) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = msg;
            diag.span = span ? *span : at;
            diagnostics.push_back(std::move(diag));
        };
        if (su->memspace) {
            for (const auto &m : su->members) {
                for (const auto &sd : m.declarators) {
                    if (!sd.declarator) continue;
                    const auto c = memspaceOfType(canonicalTypeRepr(m.specifiers, sd.declarator));
                    if (c && *c != *su->memspace)
                        report(name + " is claimed for memory " + std::to_string(*su->memspace)
                                   + " but embeds a member whose type is claimed for "
                                   + (*c < 0 ? std::string("different memories") : "memory " + std::to_string(*c))
                                   + " (wvmcc_memspace)",
                               m.span);
                }
            }
        } else if (const auto c = memspaceOfType(self); c && *c < 0) {
            report(name + " embeds members whose types are claimed for different memories (wvmcc_memspace)", std::nullopt);
        }
        for (const auto &m : su->members)
            for (const auto &ts : m.specifiers.typeSpecifiers)
                if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su && ts.su != su)
                    visit(ts.su, m.span ? *m.span : at, depth + 1);
    };
    for (const auto &ts : specs.typeSpecifiers)
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su)
            visit(ts.su, wvmcc::SourceSpan{}, 0);
}

void Semantic::checkMemspaceSignature(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl,
                                      const wvmcc::SourceSpan &span,
                                      std::vector<wvmcc::Diagnostic> &diagnostics) const {
    if (!decl) return;
    auto ft = canonicalTypeRepr(specs, decl);
    while (ft && ft->kind == TypeNode::Kind::Qualified && ft->pointee) ft = ft->pointee;
    if (!ft || ft->kind != TypeNode::Kind::Function) return;
    auto report = [&](const std::string &what, int c) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "a " + what + " whose type is claimed for "
                       + (c < 0 ? std::string("different memories") : "memory " + std::to_string(c))
                       + " (wvmcc_memspace) cannot be passed or returned by value";
        diag.span = span;
        diagnostics.push_back(std::move(diag));
    };
    if (const auto c = memspaceOfType(ft->element)) report("return value", *c);
    for (const auto &p : ft->params)
        if (const auto c = memspaceOfType(p)) report("parameter", *c);
}

void Semantic::checkMemspaceDeclaration(const DeclarationPtr &d, bool fileScope,
                                        std::vector<wvmcc::Diagnostic> &diagnostics) const {
    if (!d || !d->declarator || d->specifiers.hasStorage(StorageClass::Typedef)) return;
    if (isFunctionDeclarator(d->declarator)) {
        checkMemspaceSignature(d->specifiers, d->declarator, d->span, diagnostics);
        return;
    }
    // A declaration that only refers to an object defined elsewhere puts nothing
    // anywhere; the definition is checked where it is.
    if (d->specifiers.hasStorage(StorageClass::Extern)) return;
    const auto claim = memspaceOfType(canonicalTypeRepr(d->specifiers, d->declarator));
    if (!claim) return;
    const int c = *claim;
    int lives = 0;
    if (!fileScope && !d->specifiers.hasStorage(StorageClass::Static)
        && !d->specifiers.hasStorage(StorageClass::ThreadLocal)) {
        lives = 1;   // an automatic object is in the shadow stack
    } else if (fileScope) {
        for (const auto &a : d->gnuAttributes)
            if (a.name == "wvmcc_memidx" && !a.intArgs.empty()) lives = (int)a.intArgs.front();
    }
    if (c == lives) return;
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = "an object whose type is claimed for "
                   + (c < 0 ? std::string("different memories") : "memory " + std::to_string(c))
                   + " (wvmcc_memspace) cannot be defined here, where it would live in memory "
                   + std::to_string(lives);
    diag.span = d->span;
    diagnostics.push_back(std::move(diag));
}

void Semantic::checkMemidxAttribute(const DeclarationPtr &d, bool fileScope,
                                    std::vector<wvmcc::Diagnostic> &diagnostics) const {
    if (!d || !d->declarator || d->declarator->kind == Declarator::Kind::Function
        || d->specifiers.hasStorage(StorageClass::Typedef))
        return;
    for (const auto &a : d->gnuAttributes) {
        if (a.name != "wvmcc_memidx") continue;
        auto reject = [&](const std::string &msg) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = msg;
            diag.span = d->span;
            diagnostics.push_back(std::move(diag));
        };
        if (!fileScope) {
            reject("wvmcc_memidx is allowed only on a file-scope declaration");
            return;
        }
        if (a.intArgs.empty()) { reject("wvmcc_memidx requires an integer memory index"); return; }
        const long long n = a.intArgs.front();
        if (n < 2 || n > 14)
            reject("wvmcc_memidx index must be in 2..14 (0/1 reserved, 15 is the function-pointer tag)");
        return;
    }
}

// #323: __builtin_wvmcc_longjmp makes a TU define and export the longjmp tag
// (#133), and a TU that calls setjmp imports that tag to catch with; one TU
// cannot do both. Only libc's setjmp.c throws, and it calls no setjmp. Each
// longjmp call is reported, wherever it stands relative to the setjmp calls.
void Semantic::checkLongjmpTagOwner(std::vector<wvmcc::Diagnostic> &diagnostics) const {
    if (!tuCallsSetjmp_) return;
    for (const auto &call : longjmpCalls_) {
        if (!call || !reportedOnce_.insert(call.get()).second) continue;
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "a translation unit cannot both define the longjmp tag and call setjmp";
        diag.span = call->span;
        diagnostics.push_back(std::move(diag));
    }
}

void Semantic::onDeclaration(const DeclarationPtr &d) {
    if (!d) return;
    // #221: in scope from here on (this hook runs before the initializer is
    // visited, so `int *p = (int *)&p;` sees p).
    if (functionDepth == 0) {
        // #302: bind this declaration's typedef-names (also in a typedef's
        // body and in struct members) before recording a typedef it declares.
        bindTypedefNames(d->specifiers);
        if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef) && d->declarator) {
            std::string tn = declaratorName(d->declarator);
            if (!tn.empty() && !fileTypedefs_.count(tn)) fileTypedefs_.emplace(tn, d);
        }
        if (d->declarator) fileScopeDeclaredSoFar_.insert(declaratorName(d->declarator));
        recordEnumerators(d->specifiers, fileScopeDeclaredSoFar_);
    } else {
        recordEnumerators(d->specifiers, blockEnumeratorsSoFar_);
    }
    checkDeclaratorParamBounds(d->declarator);   // #296 (D6)
    if (functionDepth > 0) visitOwnArrayBounds(d->declarator);   // #324
    (void)d;
    // The signature-compatibility / declared-type / def-counting bookkeeping
    // below only applies at file scope. Inside a function, local declarations
    // have their own scope and must not collide with file-scope (or
    // each-other-across-functions) names. Block-scope declarations still need
    // their own diagnostics, though, so handle those here before returning.
    if (functionDepth > 0) {
        // #295: bind this declaration's typedef-names first, so a typedef that
        // names an outer one (`typedef T T;`) is bound to the outer one.
        bindTypedefNames(d->specifiers);
        // Record a block-scope typedef-name before any later declaration in
        // this scope can refer to it. Done ahead of the checks below so a
        // declaration cannot see a half-registered scope.
        if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef) && d->declarator) {
            std::string tn = declaratorName(d->declarator);
            // First declaration wins, matching the file-scope resolver's
            // first-match scan; a redeclaration in the same scope is a separate
            // constraint this does not attempt to diagnose.
            if (!tn.empty() && !localTypedefs.empty() && !localTypedefs.back().count(tn))
                localTypedefs.back().emplace(tn, d);
        }
        // #267: the parser folded each use of a block enumerator to the value
        // it computed, and it cannot size `sizeof expr` (6.6p6), so such an
        // enumerator got the running value instead. Recompute the values in
        // order (6.7.2.2p3), resolving types as _Static_assert does (#81), and
        // rewrite the folded uses; a later enumerator's value refers to an
        // earlier one through those uses, so it sees the corrected value.
        for (const auto &ts : d->specifiers.typeSpecifiers) {
            if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::Enum || !ts.en || !ts.en->hasBody) continue;
            ConstExprEvaluator::ResolverScope resolver(
                [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; });
            // #321 (A41): the range checks, once per enumeration body.
            const bool checkRange = curDiagnostics && enumRangeChecked_.insert(ts.en.get()).second;
            long long next = 0;
            for (const auto &e : ts.en->enumerators) {
                long long val = next;
                if (e.value) {
                    if (auto v = ConstExprEvaluator::evalIntegerConstantExpr(*e.value)) {
                        val = *v;
                        // 6.7.2.2p2, as checkExternal reports it at file scope.
                        if (checkRange && (*v < -2147483648LL || *v > 2147483647LL)) {
                            Diagnostic d;
                            d.severity = Diagnostic::Severity::Error;
                            d.message = "enumerator value " + std::to_string(*v) + " is not representable as 'int'";
                            d.span = e.value.value()->span;
                            curDiagnostics->push_back(std::move(d));
                        } else if (checkRange) {
                            diagnoseUnsignedEnumerator(*e.value, *v, *curDiagnostics);
                        }
                    } else if (curDiagnostics) {
                        // #293: 6.7.2.2p2, as checkExternal reports it at file scope.
                        Diagnostic d;
                        d.severity = Diagnostic::Severity::Error;
                        d.message = "enumerator value must be an integer constant expression";
                        d.span = e.value.value()->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                }
                if (e.foldedUses)
                    for (const auto &u : *e.foldedUses)
                        if (auto il = std::dynamic_pointer_cast<IntegerLiteral>(u)) il->value = val;
                next = val + 1;
            }
        }
        if (curDiagnostics) {
            // #321: the constraints checkDeclaration checks at file scope.
            checkDeclarationConstraints(d, *curDiagnostics);
            checkStructMembers(d->specifiers, *curDiagnostics);   // #321 (A42, A43, A32b)
            checkMemspaceMembers(d->specifiers, *curDiagnostics);   // #333
            // #321 (A29): 6.7.1p3, a block-scope `_Thread_local` comes with
            // `static` or `extern`.
            if (d->specifiers.hasStorage(StorageClass::ThreadLocal)
                && !d->specifiers.hasStorage(StorageClass::Static)
                && !d->specifiers.hasStorage(StorageClass::Extern)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "'_Thread_local' at block scope requires 'static' or 'extern'";
                diag.span = d->span;
                curDiagnostics->push_back(std::move(diag));
            }
            // #321 (A40): 6.7.2.3p1, a tag defined at most once in a block
            // scope (an inner block may define it again). A body shared by the
            // declarators of one declaration is counted once.
            for (const auto &ts : d->specifiers.typeSpecifiers) {
                const void *body = nullptr;
                std::optional<std::string> tag;
                if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su && ts.su->hasBody) {
                    body = ts.su.get(); tag = ts.su->name;
                } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum && ts.en && ts.en->hasBody) {
                    body = ts.en.get(); tag = ts.en->name;
                }
                if (!body || !tag || blockTagDefs_.empty() || !blockSeenTagBodies_.insert(body).second) continue;
                if (!blockTagDefs_.back().insert(*tag).second) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "duplicate tag definition for '" + *tag + "'";
                    diag.span = d->span;
                    curDiagnostics->push_back(std::move(diag));
                }
            }
            // Block-scope declaration-time constraint checks (same as file
            // scope): tag-kind mismatch, bit-field widths, array sizes.
            checkTagKinds(d->specifiers, d->span, *curDiagnostics);
            checkBitfields(d->specifiers, *curDiagnostics);
            checkMemberArraySizes(d->specifiers, *curDiagnostics);   // #218
            {
                // #281: under the resolver the block-scope VM check uses, so
                // a `sizeof expr` bound (an integer constant expression) is
                // not taken for a VLA bound.
                ConstExprEvaluator::ResolverScope resolver(
                    [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; });
                checkMemberVariablyModified(d->specifiers, *curDiagnostics);
            }
            checkMemberRestrictPointers(d->specifiers, *curDiagnostics);   // #254
            if (d->declarator) diagnoseRestrictFunctionPointer(d->specifiers, d->declarator, *curDiagnostics);   // #254
            // #260: as at file scope, except a typedef and a function declaration.
            if (d->declarator && !isFunctionDeclarator(d->declarator)
                && !d->specifiers.hasStorage(StorageClass::Typedef))
                diagnoseRestrictNonPointer(d->specifiers, *curDiagnostics);
            if (d->declarator) checkArraySizes(d->declarator, *curDiagnostics);
            checkMemidxAttribute(d, /*fileScope=*/false, *curDiagnostics);   // #323
            checkMemspaceDeclaration(d, /*fileScope=*/false, *curDiagnostics);   // #333
            // #320: 6.7.6.2p1, an array size shall have integer type; a
            // floating one (`int a[1.0]`, `int a[d]`) is reported at the size.
            // (At file scope and in a member it is already rejected as a VM
            // type.) The size is visited, and reports, on its own, so the
            // type asked for here must not report.
            for (auto cur = d->declarator; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
                if (cur->kind != Declarator::Kind::Array || !cur->array.size.has_value() || !*cur->array.size)
                    continue;
                const auto &sz = *cur->array.size;
                auto *out = curDiagnostics;
                curDiagnostics = nullptr;
                const bool floating = tcIsKnownFloating(typeOfExpr(sz).type);
                curDiagnostics = out;
                if (floating && reportedOnce_.insert(sz.get()).second) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "size of array has non-integer type (C17 6.7.6.2p1)";
                    diag.span = sz->parenSpan.value_or(sz->span);
                    curDiagnostics->push_back(std::move(diag));
                }
            }
            // #184: every `[n]` designator within its array's bounds; the
            // file-scope initializer checks do not run at block scope, so
            // values left over are checked here too (#216).
            if (d->declarator && d->initializer.has_value())
                checkDesignatorIndexRanges(canonicalTypeRepr(d->specifiers, d->declarator),
                                           d->initializer.value(), *curDiagnostics, *this,
                                           /*excess=*/true);
            // C 6.7.3p10, same rule as the file-scope path in checkDeclaration:
            // qualifying a function type is undefined. The qualifier reaches the
            // function type only when the specifiers themselves name one, which
            // takes a typedef-name — at block scope that typedef may be either a
            // file-scope one or one declared in an enclosing block.
            if (d->specifiers.typeQualFlags != TypeQualifier::None
                && specifiersNameFunctionType(d->specifiers)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "type qualifiers on function type are undefined behavior";
                diag.span = d->span;
                curDiagnostics->push_back(std::move(diag));
            }
        }
        if (curDiagnostics && d->declarator) {
            // A variably modified type at block scope (#173): the forms
            // named below are supported and the rest are rejected. This used
            // to be a warning, and the declaration was then miscompiled.
            // #235: `sizeof` of a declared object in a bound
            // (`int e[sizeof d / sizeof d[0]]`) is an integer constant
            // expression; resolve it as _Static_assert does (#81).
            ConstExprEvaluator::ResolverScope resolver(
                [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; });
            // #293, #295: a block-scope declaration of variably modified type
            // is supported: a VLA, multi-dimensional too, a pointer to one,
            // and a typedef of either; an object's own constraints are
            // checked instead, on its resolved type, so that `static T x` is
            // diagnosed for a VLA typedef T. A function declaration with a VM
            // return type is still rejected. #296: `[*]` outside a prototype
            // gets D7's message; a parameter's type does not make the
            // declaration variably modified.
            const bool vmDeclarator = ConstExprEvaluator::findVariablyModifiedLayer(d->declarator).has_value();
            if (diagnoseStarLayer(d->declarator)) {
                // #296 (D7): reported at the `[*]`.
            } else if (vmDeclarator && !ConstExprEvaluator::isBlockScopeVLA(d->declarator)
                && !isBlockScopeVMObject(d->declarator)) {
                diagnoseVMDeclarator(d->declarator, false);
            } else if (!d->specifiers.hasStorage(StorageClass::Typedef) && d->declarator
                       && !isFunctionDeclarator(d->declarator)) {
                auto objTy = canonicalTypeRepr(d->specifiers, d->declarator);
                if (ConstExprEvaluator::isVlaType(objTy)) diagnoseBlockScopeVLA(d);
                else if (ConstExprEvaluator::isVmType(objTy)) diagnoseBlockScopeVM(d);
            }
            // Codegen evaluates a bound without that resolver, so a bound that
            // needs it is folded here to its value.
            for (DeclaratorPtr cur = d->declarator; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
                if (cur->kind != Declarator::Kind::Array || !cur->array.size.has_value() || !*cur->array.size)
                    continue;
                const auto &sz = *cur->array.size;
                if (!ConstExprEvaluator::dependsOnUnresolvedSizeof(sz)) continue;
                if (auto v = ConstExprEvaluator::evalIntegerConstantExpr(sz)) cur->array.size = makeIntegerLiteral(*v);
            }
        }
        // #197: a block-scope `static` object is initialized from static data,
        // like a file-scope one, so its initializer gets the same fully braced
        // form (see normalizeBraceElision) before the static-data encoder sees
        // it. Automatic objects are initialized by code that follows brace
        // elision itself.
        // #235: `{ "abc" }` for a character array is `"abc"` (6.7.9p14).
        if (d->initializer.has_value() && d->declarator && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef))
            unbraceStringInitializer(canonicalTypeRepr(d->specifiers, d->declarator), d->initializer.value());
        if (curDiagnostics && d->initializer.has_value() && d->declarator && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef))
            diagnoseStringArrayInit(canonicalTypeRepr(d->specifiers, d->declarator), d->initializer.value(),
                                    *curDiagnostics);   // #321 (A45)
        if (d->initializer.has_value() && d->declarator
            && !isFunctionDeclarator(d->declarator)
            && d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static))
            normalizeBraceElision(canonicalTypeRepr(d->specifiers, d->declarator),
                                  d->initializer.value(), *this);
        // #235: an object's array of unknown size is completed here, before the
        // object is recorded below, so sema (sizeof, _Static_assert, an array
        // bound) sees its size; it used to be completed only by codegen
        // (FunctionCodegen), whose completion is no longer reached for it.
        if (d->initializer.has_value() && d->declarator && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern))
            completeDeclaredArraySize(findFirstArrayDeclaratorWithoutSize(d->declarator),
                                      canonicalTypeRepr(d->specifiers, d->declarator),
                                      d->initializer.value(), *this);
        // #248 / #238: a block-scope struct/union object initialized with an
        // expression of incompatible type is an error (6.7.9p13, 6.5.16.1).
        // For static/_Thread_local the rule is absolute (no constant-expr can
        // be a struct value), so any Expr init is rejected.
        // For automatic storage a compatible copy-init (`struct T v = other;`)
        // is valid, so we only reject when the expression does not name an
        // object of the same struct/union type (shared StructOrUnionSpecifier).
        if (curDiagnostics && d->initializer.has_value() && d->declarator
            && !isFunctionDeclarator(d->declarator)
            && d->initializer.value() && d->initializer.value()->kind == Initializer::Kind::Expr) {
            auto t = canonicalTypeRepr(d->specifiers, d->declarator);
            while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
            if (t && (t->kind == TypeNode::Kind::Struct || t->kind == TypeNode::Kind::Union)) {
                bool isStaticOrTL = d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                    || d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal);
                if (isStaticOrTL) {
                    // 6.7.9p4: no constant expression can be of struct/union type
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "invalid initializer for struct/union";
                    diag.span = d->span;
                    curDiagnostics->push_back(std::move(diag));
                } else {
                    // Automatic storage: allow copy-init from a same-type object.
                    auto exprType = typeOfExpr(d->initializer.value()->expr).type;
                    while (exprType && exprType->kind == TypeNode::Kind::Qualified && exprType->pointee)
                        exprType = exprType->pointee;
                    bool compatible = exprType && t->su && exprType->su && t->su == exprType->su;
                    if (!compatible) {
                        Diagnostic diag;
                        diag.severity = Diagnostic::Severity::Error;
                        diag.message = "invalid initializer for struct/union";
                        // At the declarator, matching host cc's position.
                        diag.span = d->declarator ? d->declarator->span : d->span;
                        curDiagnostics->push_back(std::move(diag));
                    }
                }
            } else if (tcIsKnownScalar(t)
                       && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                       && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal)
                       && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
                // #240: an automatic scalar initialized with an expression of
                // struct/union type (6.7.9p11, 6.5.16.1p1), at the declarator
                // as host cc reports it. typeOfExpr only reports into
                // curDiagnostics; the initializer is visited (and reports)
                // on its own, so the type asked for here must not report.
                auto *out = curDiagnostics;
                curDiagnostics = nullptr;
                const auto initRes = typeOfExpr(d->initializer.value()->expr);
                curDiagnostics = out;
                const auto &exprType = initRes.type;
                // #320: the rest of 6.5.16.1p1 (6.7.9p11), reported the same way.
                const std::string why = d->initializer.value()->expr
                    ? assignMismatch(t, initRes, d->initializer.value()->expr) : std::string();
                // #320: a void expression has no value to initialize with
                // (6.3.2.2p1); reported the same way.
                if (tcIsStructOrUnion(exprType) || tcIsVoid(exprType) || !why.empty()) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = tcIsVoid(exprType)
                        ? "initializing a scalar with an expression of void type"
                        : tcIsStructOrUnion(exprType)
                        ? "initializing a scalar with an expression of struct/union type"
                        : "initialization " + why;
                    // At the declared identifier (past any `*`), as host cc.
                    DeclaratorPtr id = d->declarator;
                    while (id && id->kind != Declarator::Kind::Identifier && id->inner.has_value())
                        id = id->inner.value();
                    diag.span = (id && id->kind == Declarator::Kind::Identifier && id->nameSpan)
                        ? *id->nameSpan : d->declarator->span;
                    curDiagnostics->push_back(std::move(diag));
                }
            } else if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                       || d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal)) {
                diagnoseStaticScalarInit(d, t);   // #320
            }
        }
        // #237: a scalar, automatic or static, takes a single value, braced or
        // not (6.7.9p11); a second value in the braces has no object to
        // initialize (6.7.9p2). Reported once, at that second value, with the
        // file-scope message and position (validateInitializerAgainstType,
        // which does not run at block scope). A block-scope extern with an
        // initializer is already an error (6.7.9p5) and is not reported again.
        if (curDiagnostics && d->initializer.has_value() && d->declarator
            && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)
            && d->initializer.value() && d->initializer.value()->kind == Initializer::Kind::List
            && d->initializer.value()->clauses.size() > 1) {
            auto t = canonicalTypeRepr(d->specifiers, d->declarator);
            while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
            if (tcIsKnownScalar(t)) {
                const auto &init = d->initializer.value();
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "too many initializers for scalar";
                diag.span = init->clauses[1].init ? init->clauses[1].init->span : init->span;
                curDiagnostics->push_back(std::move(diag));
            }
        }
        // #287: likewise a scalar's `{}` and its `{ { … } }`, with the
        // file-scope messages and positions (diagnoseScalarBraceForm), so
        // automatic and static objects are rejected as file-scope ones are.
        if (curDiagnostics && d->initializer.has_value() && d->declarator
            && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern))
            diagnoseScalarBraceForm(canonicalTypeRepr(d->specifiers, d->declarator),
                                    d->initializer.value(), /*reportNested=*/true, *curDiagnostics);
        if (curDiagnostics) {
            // Block-scope external-linkage object with an initializer is an
            // error; block-scope `static` is fine (no linkage, C 6.2.2p6).
            if (d->initializer.has_value()
                && d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "declaration at block scope with external linkage shall not have an initializer";
                diag.span = d->span;
                curDiagnostics->push_back(std::move(diag));
            }
            // C 6.7.4p3: an inline definition with external linkage shall not
            // contain a definition of a modifiable object with static storage
            // duration. (A `const` static object is not modifiable → allowed.)
            if (inInlineExternalDef_
                && d->declarator
                && !isFunctionDeclarator(d->declarator)
                && d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                && !specsDeclObjectIsConst(d->specifiers, d->declarator)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "inline definition with external linkage shall not "
                               "define a modifiable static-duration object";
                diag.span = d->span;
                curDiagnostics->push_back(std::move(diag));
            }
            // C 6.7.1: a block-scope function declaration shall have no explicit
            // storage-class specifier other than extern.
            if (d->declarator && isFunctionDeclarator(d->declarator)
                && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)
                && (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                    || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Auto)
                    || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Register))) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "function with block scope shall have no explicit storage-class";
                diag.span = d->span;
                curDiagnostics->push_back(std::move(diag));
            }
            // 6.7p7: a declared object (other than via a pointer, or an extern
            // declaration completed elsewhere) shall have a complete type. Reject
            // a block-scope object whose named struct/union tag is never defined.
            if (d->declarator && !isFunctionDeclarator(d->declarator)
                && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
                && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
                auto objTy = canonicalTypeRepr(d->specifiers, d->declarator);
                if (!objTy) objTy = buildTypeFromDeclaration(d->specifiers, d->declarator, false, nullptr);
                if (objTy && (objTy->kind == TypeNode::Kind::Struct
                              || objTy->kind == TypeNode::Kind::Union)
                    && objTy->su && objTy->su->name.has_value()) {
                    bool complete = objTy->su->hasBody
                        || structUnionTagDefs.count(*objTy->su->name) != 0;
                    if (!complete) {
                        Diagnostic diag;
                        diag.severity = Diagnostic::Severity::Error;
                        diag.message = "variable has incomplete type '"
                            + (objTy->kind == TypeNode::Kind::Union ? std::string("union ")
                                                                    : std::string("struct "))
                            + *objTy->su->name + "'";
                        diag.span = d->span;
                        curDiagnostics->push_back(std::move(diag));
                    }
                }
            }
        }
        // #215: a block-scope `extern` object or function declaration declares
        // a name with linkage. It is not a local and is not in the file-scope
        // tables, so remember it: the end-of-TU check must treat it as
        // declared (its definition may be in another TU), not as undeclared.
        if (d->declarator && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
            && (isFunctionDeclarator(d->declarator)
                || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern))) {
            std::string nm = declaratorName(d->declarator);
            if (!nm.empty()) blockLinkageNames_.insert(nm);
            if (!nm.empty() && (isFunctionDeclarator(d->declarator)
                                || d->declarator->kind == Declarator::Kind::Array))
                blockExternAddressNames_.insert(nm);   // #259
            if (!nm.empty() && d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal))
                fileScopeThreadLocalNames_.insert(nm);   // #259: an extern _Thread_local object
            if (!nm.empty() && !isFunctionDeclarator(d->declarator)) {   // #274: an extern object
                auto ty = canonicalTypeRepr(d->specifiers, d->declarator);
                if (!ty) ty = buildTypeFromDeclaration(d->specifiers, d->declarator, false, nullptr);
                if (ty && !blockExternTypes_.empty()) blockExternTypes_.back()[nm] = ty;
            }
        }
        // #321 (A28): 6.7p3, a name with linkage (an extern object, a
        // function) and one without (an object, a parameter) are not declared
        // in the same block scope.
        if (curDiagnostics && d->declarator && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
            && !localScopes.empty() && !blockLinkageScope_.empty()) {
            const std::string nm = declaratorName(d->declarator);
            const bool hasLinkage = isFunctionDeclarator(d->declarator)
                || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern);
            const bool conflict = !nm.empty()
                && (hasLinkage ? localScopes.back().count(nm) != 0 : blockLinkageScope_.back().count(nm) != 0);
            if (conflict) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = hasLinkage
                    ? "declaration of '" + nm + "' with linkage follows a declaration without linkage in the same scope"
                    : "declaration of '" + nm + "' without linkage follows a declaration with linkage in the same scope";
                diag.span = d->declarator->span;
                curDiagnostics->push_back(std::move(diag));
            }
            if (hasLinkage && !nm.empty()) blockLinkageScope_.back().insert(nm);
        }
        // Record the object in the current block scope and diagnose a
        // redefinition of an ordinary identifier in the same scope
        // (C 6.7p3 — no two declarations of the same identifier with no
        // linkage in the same scope, except as permitted). We only diagnose
        // objects (not typedefs, not extern/block-scope-function declarations
        // which have linkage) to stay conservative.
        if (d->declarator && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
            std::string nm = declaratorName(d->declarator);
            if (!nm.empty()) {
                LocalSym sym;
                bool vm2 = false;
                sym.type = canonicalTypeRepr(d->specifiers, d->declarator);
                if (!sym.type) sym.type = buildTypeFromDeclaration(d->specifiers, d->declarator, false, &vm2);
                sym.isConst = declarationObjectIsConst(d);
                sym.isRegister = d->specifiers.hasStorage(wvmcc::parser::StorageClass::Register);
                sym.staticStorage = d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                                    && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal);   // #259
                sym.threadLocal = d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal);   // #317
                sym.decl = d.get();                                                                     // #317
                sym.span = d->declarator->span;
                if (!declareLocal(nm, sym) && curDiagnostics) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "redefinition of '" + nm + "'";
                    diag.span = d->declarator->span;
                    curDiagnostics->push_back(std::move(diag));
                }
                // #317: an automatic object is initialized by code, whose
                // initializer walk rejects an elided clause for a member with
                // no scalar member.
                if (!sym.staticStorage && !sym.threadLocal && d->initializer
                    && *d->initializer && (*d->initializer)->kind == Initializer::Kind::List)
                    checkEmptyAggregateInit(sym.type, *d->initializer);
            }
        }
        // #259: a block-scope static or _Thread_local scalar is initialized
        // from a constant expression (6.7.9p4), as at file scope; run-time
        // initialization is kept only for a constant wvmcc cannot encode.
        // After the object is recorded, so `static int *p = &p;` sees p. A
        // struct/union initialized from an expression is #248's, above.
        if (curDiagnostics && d->initializer.has_value() && d->initializer.value() && d->declarator
            && !isFunctionDeclarator(d->declarator)
            && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
            && (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                || d->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal))) {
            auto t = unqualified(canonicalTypeRepr(d->specifiers, d->declarator));
            const bool scalar = t && (t->kind == TypeNode::Kind::Pointer || t->kind == TypeNode::Kind::Enum
                                      || (t->kind == TypeNode::Kind::Builtin && !t->simple.empty()));
            const auto &init = d->initializer.value();
            ExprPtr value;
            if (init->kind == Initializer::Kind::Expr) value = init->expr;
            else if (init->clauses.size() == 1 && init->clauses[0].designators.empty()
                     && init->clauses[0].init && init->clauses[0].init->kind == Initializer::Kind::Expr)
                value = init->clauses[0].init->expr;   // `{ e }`
            if (scalar && value) {
                // typeOfExpr only reports into curDiagnostics; the operand
                // types asked for here must not report a second time.
                auto *out = curDiagnostics;
                curDiagnostics = nullptr;
                ExprPtr culprit;
                const bool constant = exprIsBlockStaticInitConstant(value, culprit);
                // #273: an unbraced member value at the member name, as at
                // file scope; a braced scalar `{ e }` keeps its position.
                // Before curDiagnostics is back: fileInitCulpritSpan asks typeOfExpr.
                wvmcc::SourceSpan span;
                if (!constant)
                    span = init->kind == Initializer::Kind::Expr ? fileInitCulpritSpan(culprit ? culprit : value)
                                                                 : blockInitCulpritSpan(culprit ? culprit : value);
                curDiagnostics = out;
                if (!constant) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "initializer element is not a compile-time constant";   // #283: host cc's
                    diag.span = span;
                    out->push_back(std::move(diag));
                }
            } else if (!scalar && init->kind == Initializer::Kind::List && t
                       && (t->kind == TypeNode::Kind::Array || t->kind == TypeNode::Kind::Struct
                           || t->kind == TypeNode::Kind::Union)) {
                // #264: the same rule for every expression of a braced
                // aggregate initializer (normalized above for a static).
                // Reported once, like host cc: at the culprit that comes
                // first in the source.
                auto *out = curDiagnostics;
                curDiagnostics = nullptr;
                std::optional<wvmcc::SourceSpan> first;
                std::function<void(const InitializerPtr &)> visit = [&](const InitializerPtr &in) {
                    if (!in) return;
                    if (in->kind == Initializer::Kind::List) {
                        for (const auto &c : in->clauses) visit(c.init);
                        return;
                    }
                    ExprPtr culprit;
                    if (!in->expr || exprIsBlockStaticInitConstant(in->expr, culprit)) return;
                    auto span = fileInitCulpritSpan(culprit ? culprit : in->expr);   // #273
                    if (!first || span.begin.line < first->begin.line
                        || (span.begin.line == first->begin.line && span.begin.column < first->begin.column))
                        first = span;
                };
                visit(init);
                curDiagnostics = out;
                if (first) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "initializer element is not a compile-time constant";   // #283: host cc's
                    diag.span = *first;
                    out->push_back(std::move(diag));
                }
            }
        }
        return;
    }
    // perform a simple declaration compatibility check based on compact signature
    if (d->declarator) {
        std::string name = declaratorName(d->declarator);
        if (name.empty()) {
            if (curDiagnostics) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "unnamed declarator";
                diag.span = d->declarator->span;
                curDiagnostics->push_back(std::move(diag));
            }
            return;
        }
        std::string sig = signatureForDeclaration(d);
        bool vm = false;
        auto tn = buildTypeFromDeclaration(d->specifiers, d->declarator, false, &vm);
        if (vm && curDiagnostics) {
            Diagnostic diag;
            if (functionDepth == 0) {
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "variably-modified type not allowed at file scope";
            } else {
                diag.severity = Diagnostic::Severity::Warning;
                diag.message = "declaration has variably-modified type";
            }
            diag.span = d->declarator->span;
            curDiagnostics->push_back(std::move(diag));
        }
        auto typeNode = tn;
        // produce canonical form (resolve typedefs) when possible
        auto canonRepr = canonicalTypeRepr(d->specifiers, d->declarator);
        auto it = declaredSignatures.find(name);
            if (it != declaredSignatures.end() && it->second != sig && curDiagnostics) {
            std::string prev = it->second;
            int prevLine = -1;
            auto itspan = declaredSignatureSpan.find(name);
            if (itspan != declaredSignatureSpan.end()) prevLine = itspan->second.begin.line;
            auto itype = declaredTypeRepr.find(name);
            bool typesCompatible = itype != declaredTypeRepr.end()
                && redeclTypesCompatible(itype->second, canonRepr);
            // Qualifier-only differences are checked first: redeclTypesCompatible
            // (like typeNodesEqual) ignores top-level qualifiers, so it must not
            // be allowed to mask a genuine `int x;` vs `const int x;` mismatch.
            if (stripQualParts(prev) == stripQualParts(sig)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "incompatible declaration for '" + name + "': qualifiers differ" + (prevLine>0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
                diag.span = d->declarator->span;
                curDiagnostics->push_back(std::move(diag));
            } else if (typesCompatible) {
                // Signature strings differ but the types are compatible — e.g. an
                // unprototyped `int f()` beside a prototype `int f(int,int)`
                // (C 6.2.7, 6.7.6.3p14). No diagnostic; adopt the prototyped form
                // as the composite type so a later definition matches it.
                if (canonRepr && canonRepr->kind == TypeNode::Kind::Function
                    && canonRepr->hasParamTypeList) {
                    declaredSignatures[name] = sig;
                    if (d->declarator) declaredSignatureSpan[name] = d->declarator->span;
                    declaredTypeRepr[name] = canonRepr;
                }
            } else if (itype != declaredTypeRepr.end()) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "incompatible declaration for '" + name + "': type mismatch" + (prevLine > 0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
                    diag.span = d->declarator->span;
                    curDiagnostics->push_back(std::move(diag));
            } else {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "incompatible declaration for '" + name + "'" + (prevLine>0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
                    diag.span = d->declarator->span;
                    curDiagnostics->push_back(std::move(diag));
            }
        } else if (auto itype = declaredTypeRepr.find(name);
                   it != declaredSignatures.end() && curDiagnostics
                   && itype != declaredTypeRepr.end() && itype->second && canonRepr
                   && itype->second->kind == TypeNode::Kind::Function
                   && canonRepr->kind == TypeNode::Kind::Function
                   && functionTypesPositivelyIncompatible(*this, itype->second, canonRepr,
                          oldStyleDefinitionInvolved(tu_, name, d->declarator))) {
            // #193: as in onFunctionDef — the signature strings agree, but the
            // function types are not compatible (6.7p4, 6.7.6.3p15).
            int prevLine = -1;
            auto itspan = declaredSignatureSpan.find(name);
            if (itspan != declaredSignatureSpan.end()) prevLine = itspan->second.begin.line;
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "incompatible declaration for '" + name + "': type mismatch" + (prevLine > 0 ? (" (previous at line " + std::to_string(prevLine) + ")") : std::string());
            diag.span = d->declarator->span;
            curDiagnostics->push_back(std::move(diag));
        } else {
            declaredSignatures[name] = sig;
            if (d->declarator) declaredSignatureSpan.emplace(name, d->declarator->span);
            if (canonRepr) declaredTypeRepr[name] = canonRepr;
        }
            // #320: a file-scope scalar's initializer, now that the names
            // declared before it have their types.
            diagnoseStaticScalarInit(d, canonRepr);
            // #246: give each `sizeof expr` in the initializer its value, for
            // code generation to use (see recordExprSizeofValues). Here, not in
            // checkDeclaration: run() calls checkDeclaration before this
            // traversal records file-scope types, so names had none there.
            // The resolvers are onStaticAssert's (#81).
            if (d->initializer.has_value()) {
                ConstExprEvaluator::ResolverScope resolver(
                    [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; },
                    [this](const ExprPtr &e) -> std::optional<long long> {
                        if (!e || e->kind != Expr::Kind::Ident) return std::nullopt;
                        auto id = std::dynamic_pointer_cast<IdentifierExpr>(e);
                        if (!id) return std::nullopt;
                        auto it = seenAlign.find(id->name);
                        if (it != seenAlign.end() && it->second.value.has_value())
                            return it->second.value;
                        return std::nullopt;
                    });
                recordInitSizeofValues(d->initializer.value());
            }
    }
    
    if (d->declarator) {
        std::string rname = declaratorName(d->declarator);
        if (!rname.empty()) {
            bool isDef = false;
            if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern) && d->initializer.has_value()) isDef = true;
            if (!d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) isDef = true;
            // A bodyless function declaration (prototype) is NOT a definition,
            // even though it has no `extern`. Only function definitions (with
            // a compound-statement body) reach this code path through
            // onFunctionDef — a Declaration whose outermost declarator layer
            // is Function is always a prototype here.
            if (d->declarator && d->declarator->kind == Declarator::Kind::Function) {
                isDef = false;
            }
            // Compute canonical alignment and numeric value (if possible)
            auto [maybeVal, canon] = computeAlignFromSpecsTU(d->specifiers);
            std::string alignStr = canon;
            // A file-scope object with no initializer and no `extern` is a
            // *tentative* definition (6.9.2p2). Any number of them may appear,
            // and they may coexist with a single initialized definition, so
            // they must not be counted as external definitions for the
            // multiple-definitions check — but they still provide a definition.
            bool isTentative = isDef
                && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)
                && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                && !d->initializer.has_value()
                && !(d->declarator && d->declarator->kind == Declarator::Kind::Function);
            // record definition marker
            if (isDef && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)) {
                if (isTentative) tentativeDefs.insert(rname);
                else recordDef(rname, d->declarator->span);
            }

            // C 6.9.2p3: a tentative definition with internal linkage (a
            // file-scope `static` object with no initializer) shall not have an
            // incomplete type. The named tag may be completed later in this TU,
            // so defer the completeness check to end of translation unit.
            if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
                && !d->initializer.has_value()
                && d->declarator->kind != Declarator::Kind::Function) {
                auto objTy = canonicalTypeRepr(d->specifiers, d->declarator);
                if (!objTy) objTy = buildTypeFromDeclaration(d->specifiers, d->declarator, false, nullptr);
                if (objTy && (objTy->kind == TypeNode::Kind::Struct
                              || objTy->kind == TypeNode::Kind::Union)
                    && objTy->su && objTy->su->name.has_value() && !objTy->su->hasBody) {
                    pendingStaticTentativeTypes_.push_back(
                        {*objTy->su->name, objTy->kind == TypeNode::Kind::Union, d->span});
                }
                // #321 (A46), #329: likewise an array of unknown size, whatever
                // other declarations of the name say.
                if (!d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
                    && objTy && objTy->kind == TypeNode::Kind::Array
                    && !objTy->sizeExpr.has_value() && !objTy->arrayIsStar && !rname.empty())
                    pendingStaticArrays_.push_back({rname, d->declarator->span});
            }

            if (!rname.empty()) {
                if (isDef) {
                    // check against prior recorded definition
                    auto its = seenAlign.find(rname);
                    if (its != seenAlign.end()) {
                        // if both are numeric, compare numerically
                        if (its->second.value.has_value() && maybeVal.has_value()) {
                            if (its->second.value.value() != *maybeVal) {
                                if (curDiagnostics) {
                                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                    diag.message = "conflicting alignment specifier for '" + rname + "'";
                                    diag.span = d->span;
                                    curDiagnostics->push_back(std::move(diag));
                                }
                            }
                        } else if (its->second.canon != alignStr) {
                            // fallback string comparison
                            if (curDiagnostics) {
                                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                diag.message = "conflicting alignment specifier for '" + rname + "'";
                                diag.span = d->span;
                                curDiagnostics->push_back(std::move(diag));
                            }
                        }
                    } else {
                        seenAlign[rname] = {alignStr, maybeVal};
                        seenAlignSpan.emplace(rname, d->span);
                    }
                    if (!maybeVal.has_value()) {
                        if (its != seenAlign.end() && !its->second.canon.empty()) {
                            if (curDiagnostics) {
                                int prevLine = -1;
                                auto itspan = seenAlignSpan.find(rname);
                                if (itspan != seenAlignSpan.end()) prevLine = itspan->second.begin.line;
                                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                diag.message = "definition of '" + rname + "' has no alignment-specifier but prior declaration" + (prevLine>0 ? (" at line " + std::to_string(prevLine)) : std::string()) + " specifies alignment";
                                diag.span = d->span;
                                curDiagnostics->push_back(std::move(diag));
                            }
                        }
                    } else {
                        if (its != seenAlign.end()) {
                            if (its->second.value.has_value()) {
                                if (its->second.value.value() != *maybeVal) {
                                    if (curDiagnostics) {
                                        int prevLine = -1;
                                        auto itspan = seenAlignSpan.find(rname);
                                        if (itspan != seenAlignSpan.end()) prevLine = itspan->second.begin.line;
                                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                        std::string prevVal = its->second.value.has_value() ? std::to_string(its->second.value.value()) : its->second.canon;
                                        std::string curVal = std::to_string(*maybeVal);
                                        diag.message = "definition of '" + rname + "' has alignment (" + curVal + ") not equivalent to prior declaration" + (prevLine>0 ? (" at line " + std::to_string(prevLine) + " (" + prevVal + ")") : std::string());
                                        diag.span = d->span;
                                        curDiagnostics->push_back(std::move(diag));
                                    }
                                }
                            } else if (its->second.canon != alignStr) {
                                if (curDiagnostics) {
                                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                    diag.message = "definition of '" + rname + "' has alignment not equivalent to a prior declaration";
                                    diag.span = d->span;
                                    curDiagnostics->push_back(std::move(diag));
                                }
                            }
                        }
                    }
                } else {
                    // not a definition: compare against any recorded definition
                    auto itd = defAlign.find(rname);
                    if (itd != defAlign.end()) {
                        // if both sides have numeric values, compare numerically
                        if (itd->second.value.has_value() && maybeVal.has_value()) {
                            if (itd->second.value.value() != *maybeVal) {
                                if (curDiagnostics) {
                                    int defLine = -1;
                                    auto itdefspan = defAlignSpan.find(rname);
                                    if (itdefspan != defAlignSpan.end()) defLine = itdefspan->second.begin.line;
                                    std::string defVal = itd->second.value.has_value() ? std::to_string(itd->second.value.value()) : itd->second.canon;
                                    std::string curVal = maybeVal.has_value() ? std::to_string(*maybeVal) : alignStr;
                                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                    diag.message = "declaration of '" + rname + "' specifies alignment (" + curVal + ") not equivalent to definition" + (defLine>0 ? (" at line " + std::to_string(defLine) + " (" + defVal + ")") : std::string());
                                    diag.span = d->span;
                                    curDiagnostics->push_back(std::move(diag));
                                }
                            }
                        } else if (itd->second.canon.empty() && !alignStr.empty()) {
                            if (curDiagnostics) {
                                int defLine = -1;
                                auto itdefspan = defAlignSpan.find(rname);
                                if (itdefspan != defAlignSpan.end()) defLine = itdefspan->second.begin.line;
                                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                diag.message = "declaration of '" + rname + "' specifies alignment but definition" + (defLine>0 ? (" at line " + std::to_string(defLine)) : std::string()) + " has none";
                                diag.span = d->span;
                                curDiagnostics->push_back(std::move(diag));
                            }
                        } else if (!itd->second.canon.empty() && !alignStr.empty() && itd->second.canon != alignStr) {
                                if (curDiagnostics) {
                                    int defLine = -1;
                                    auto itdefspan = defAlignSpan.find(rname);
                                    if (itdefspan != defAlignSpan.end()) defLine = itdefspan->second.begin.line;
                                    std::string defVal = itd->second.value.has_value() ? std::to_string(itd->second.value.value()) : itd->second.canon;
                                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                    diag.message = "declaration of '" + rname + "' specifies alignment not equivalent to definition" + (defLine>0 ? (" at line " + std::to_string(defLine) + " (" + defVal + ")") : std::string());
                                    diag.span = d->span;
                                    curDiagnostics->push_back(std::move(diag));
                                }
                        }
                    } else {
                        // no definition yet: record seen alignment and conservatively
                        // error if multiple non-def declarations in this TU disagree
                        auto its = seenAlign.find(rname);
                        if (its == seenAlign.end()) {
                            seenAlign[rname] = {alignStr, maybeVal};
                        } else {
                            if (its->second.value.has_value() && maybeVal.has_value()) {
                                if (its->second.value.value() != *maybeVal) {
                                    if (curDiagnostics) {
                                        int prevLine = -1;
                                        auto itspan = seenAlignSpan.find(rname);
                                        if (itspan != seenAlignSpan.end()) prevLine = itspan->second.begin.line;
                                        std::string prevVal = its->second.value.has_value() ? std::to_string(its->second.value.value()) : its->second.canon;
                                        std::string curVal = maybeVal.has_value() ? std::to_string(*maybeVal) : alignStr;
                                        Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                        diag.message = "conflicting alignment specifiers for '" + rname + "' in this translation unit: previous" + (prevLine>0 ? (" at line " + std::to_string(prevLine)) : std::string()) + " (" + prevVal + ") vs current (" + curVal + ")";
                                        diag.span = d->span;
                                        curDiagnostics->push_back(std::move(diag));
                                    }
                                }
                            } else if (!its->second.canon.empty() && !alignStr.empty() && its->second.canon != alignStr) {
                                if (curDiagnostics) {
                                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                    diag.message = "conflicting alignment specifiers for '" + rname + "' in this translation unit";
                                    diag.span = d->span;
                                    curDiagnostics->push_back(std::move(diag));
                                }
                            }
                        }
                    }
                }
            }

            // If this is a file-scope function declaration, update summary counts
            if (functionDepth == 0 && isFunctionDeclarator(d->declarator)) {
                auto &info = functionDecls[rname];
                if (auto canon = canonicalTypeRepr(d->specifiers, d->declarator)) {
                    if (canon->kind == TypeNode::Kind::Function) info.declaresFunctionType = true;
                }
                info.totalDecls++;
                if (d->specifiers.hasFuncSpec(FunctionSpecifier::Inline)) info.inlineDecls++;
                if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) info.externDecls++;
                if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)) info.staticDecls++;
            }
        }
    }

    // If this declaration is inside a function body (block scope) and has
    // external linkage with an initializer, report error. Block-scope `static`
    // gives the identifier no linkage (C 6.2.2p6) and is allowed to have an
    // initializer.
    if (functionDepth > 0 && curDiagnostics) {
        if (d->initializer.has_value() && d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "declaration at block scope with external linkage shall not have an initializer";
            diag.span = d->span;
            curDiagnostics->push_back(std::move(diag));
        }
        // C 6.7.1: a declaration of an identifier for a function that has block
        // scope shall have no explicit storage-class specifier other than extern.
        if (d->declarator && isFunctionDeclarator(d->declarator) && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern)) {
            if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static) || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Auto) || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Register)) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "function with block scope shall have no explicit storage-class";
                diag.span = d->span;
                curDiagnostics->push_back(std::move(diag));
            }
        }
    }
}

// --- Local (block-scope) symbol table helpers -----------------------------

const Semantic::LocalSym *Semantic::lookupLocal(const std::string &name) const {
    for (auto it = localScopes.rbegin(); it != localScopes.rend(); ++it) {
        auto f = it->find(name);
        if (f != it->end()) return &f->second;
    }
    return nullptr;
}

DeclarationPtr Semantic::lookupLocalTypedef(const std::string &name) const {
    for (auto it = localTypedefs.rbegin(); it != localTypedefs.rend(); ++it) {
        auto f = it->find(name);
        if (f != it->end()) return f->second;
    }
    return nullptr;
}

DeclarationPtr Semantic::lookupFileTypedef(const std::string &name) const {
    auto f = fileTypedefs_.find(name);
    return f != fileTypedefs_.end() ? f->second : nullptr;
}

void Semantic::bindTypedefNames(DeclarationSpecifiers &specs) const {
    for (auto &ts : specs.typeSpecifiers) {
        using K = DeclarationSpecifiers::TypeSpecifier::Kind;
        if (ts.kind == K::TypedefName && !ts.typedefDecl) {
            ts.typedefDecl = lookupLocalTypedef(ts.text);
            if (!ts.typedefDecl) ts.typedefDecl = lookupFileTypedef(ts.text);   // #302
        } else if (ts.kind == K::StructOrUnion && ts.su && ts.su->hasBody) {
            if (seenStructBodies_.insert(ts.su.get()).second)
                for (auto &m : ts.su->members) bindTypedefNames(m.specifiers);
        } else if (ts.kind == K::Atomic && ts.atomicInner) {
            bindTypedefNames(*ts.atomicInner);
        }
    }
}

bool Semantic::declareLocal(const std::string &name, const LocalSym &sym) {
    if (localScopes.empty()) return true; // no active scope (shouldn't happen)
    auto &cur = localScopes.back();
    if (cur.find(name) != cur.end()) return false; // already in current scope
    cur.emplace(name, sym);
    return true;
}

// True if `specs`+`declarator` declare a top-level `const`-qualified *scalar/
// aggregate object* whose stored value cannot be modified through its name.
// We are deliberately conservative: a declarator that involves a pointer,
// array, or function layer is NOT treated as a const object here, because the
// specifier-level const then qualifies a pointee/element, not the named object
// itself (e.g. `const int *p` is a modifiable pointer to const int; `const int
// a[3]` is an array, which is non-assignable for a separate reason). This keeps
// the const-assignment diagnostic free of false positives on valid code.
static bool specsDeclObjectIsConst(const DeclarationSpecifiers &specs, const DeclaratorPtr &declarator) {
    if (!specs.hasTypeQual(TypeQualifier::Const)) return false;
    DeclaratorPtr cur = declarator;
    while (cur) {
        if (cur->kind == Declarator::Kind::Pointer
            || cur->kind == Declarator::Kind::Function
            || cur->kind == Declarator::Kind::Array) {
            return false;
        }
        if (cur->inner.has_value()) cur = cur->inner.value(); else break;
    }
    return true;
}

static bool declarationObjectIsConst(const DeclarationPtr &d) {
    if (!d) return false;
    return specsDeclObjectIsConst(d->specifiers, d->declarator);
}

void Semantic::onEnterFunction(const FunctionDefPtr &f) {
    functionDepth++;
    // C 6.7.4p7: a definition is an *inline definition* when every file-scope
    // declaration is `inline` without `extern`; such a definition has external
    // linkage unless `static`. We approximate from this definition's own
    // specifiers: inline, and neither static nor extern.
    inInlineExternalDef_ = f
        && f->specifiers.hasFuncSpec(wvmcc::parser::FunctionSpecifier::Inline)
        && !f->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)
        && !f->specifiers.hasStorage(wvmcc::parser::StorageClass::Extern);
    // Open a scope for the function's parameters and record their types so
    // typeOfExpr can resolve parameter identifiers used in the body.
    localScopes.emplace_back();
    localTypedefs.emplace_back();
    blockExternTypes_.emplace_back();   // #274
    blockTagDefs_.emplace_back();       // #321
    blockLinkageScope_.emplace_back();  // #321
    // #317: what codegen will decide about this function, from the source as written.
    curFnVariadic_ = f && f->isVariadic;
    curFnReturnType_ = f ? functionReturnType(f->specifiers, f->declarator) : nullptr;   // #320
    curAddressTaken_ = f ? AddressTakenAnalyzer().analyze(f) : AddressTakenResult{};
    curSetjmpSites_ = f ? setjmpsites::findSetjmpSites(f->body) : setjmpsites::Sites{};
    if (f) {
        for (size_t pi = 0; pi < f->params.size(); ++pi) {
            const auto &p = f->params[pi];
            if (!p.declarator) continue;
            std::string pn = declaratorName(p.declarator);
            if (pn.empty()) continue;
            LocalSym sym;
            sym.paramIndex = (int)pi;   // #317
            sym.type = canonicalTypeRepr(p.specifiers, p.declarator);
            if (!sym.type) sym.type = buildTypeFromDeclaration(p.specifiers, p.declarator, true, nullptr);
            sym.isConst = specsDeclObjectIsConst(p.specifiers, p.declarator);
            sym.span = p.declarator->span;
            // params share the function body's top scope; overwrite duplicates
            localScopes.back()[pn] = sym;
        }
    }
}

void Semantic::onExitFunction(const FunctionDefPtr &f) {
    checkJumpsIntoVmScope(f);   // #317
    for (const auto &[sw, conv] : pendingSwitches_) checkSwitchLabels(*sw, conv);   // #322
    pendingSwitches_.clear();
    curFnVariadic_ = false;
    curFnReturnType_ = nullptr;   // #320
    curAddressTaken_ = AddressTakenResult{};
    curSetjmpSites_ = setjmpsites::Sites{};
    inInlineExternalDef_ = false;
    if (functionDepth > 0) --functionDepth;
    if (!localScopes.empty()) localScopes.pop_back();
    if (!localTypedefs.empty()) localTypedefs.pop_back();
    if (!blockExternTypes_.empty()) blockExternTypes_.pop_back();   // #274
    if (!blockTagDefs_.empty()) blockTagDefs_.pop_back();           // #321
    if (!blockLinkageScope_.empty()) blockLinkageScope_.pop_back(); // #321
}

void Semantic::onEnterBlock() {
    localScopes.emplace_back();
    localTypedefs.emplace_back();
    blockExternTypes_.emplace_back();   // #274
    blockTagDefs_.emplace_back();       // #321
    blockLinkageScope_.emplace_back();  // #321
}

void Semantic::onExitBlock() {
    if (!localScopes.empty()) localScopes.pop_back();
    if (!localTypedefs.empty()) localTypedefs.pop_back();
    if (!blockExternTypes_.empty()) blockExternTypes_.pop_back();   // #274
    if (!blockTagDefs_.empty()) blockTagDefs_.pop_back();           // #321
    if (!blockLinkageScope_.empty()) blockLinkageScope_.pop_back(); // #321
}

// Forward declarations of the type-classification helpers (defined in the
// anonymous namespace lower in this TU) so the statement/expression hooks above
// their definition can use them. All unnamed namespaces in a TU are the same
// namespace, so these resolve to the same internal-linkage functions.
namespace {
bool tcIsVoid(const std::shared_ptr<TypeNode> &t);
bool tcIsStructOrUnion(const std::shared_ptr<TypeNode> &t);
bool tcIsArray(const std::shared_ptr<TypeNode> &t);
}

void Semantic::onExpr(const ExprPtr &e) {
    if (!e || !curDiagnostics) return;
    // Drive expression-level constraint diagnostics by computing the type of
    // the full expression (typeOfExpr recurses and emits diagnostics for any
    // ill-formed subexpression it encounters).
    const auto r = typeOfExpr(e);
    if (e.get() == pendingReturnValue_) {
        // #320: 6.8.6.4p3, a return value is converted as by assignment to an
        // object of the function's return type (6.5.16.1p1); at the value.
        pendingReturnValue_ = nullptr;
        const std::string why = assignMismatch(curFnReturnType_, r, e);
        if (!why.empty() && reportedOnce_.insert(e.get()).second) {
            Diagnostic d; d.severity = Diagnostic::Severity::Error;
            d.message = "return " + why;
            d.span = e->parenSpan.value_or(e->span);
            curDiagnostics->push_back(std::move(d));
        }
    }
}

// #236: a compound literal's typedef-names are resolved in place. #295:
// 6.5.2.5p1 through a VLA typedef-name, reported where the resolution first
// makes the type a VLA type (the parser reports a variable bound the type name
// spells itself).
void Semantic::resolveCompoundLiteralType(const std::shared_ptr<CompoundLiteral> &cl) const {
    if (!cl || !cl->type) return;
    const bool vlaBefore = ConstExprEvaluator::isVlaType(cl->type);
    cl->type = resolveTypeNameTypedefs(cl->type);
    if (curDiagnostics && !vlaBefore && ConstExprEvaluator::isVlaType(cl->type)) {
        Diagnostic d; d.severity = Diagnostic::Severity::Error;
        d.message = "variable length array type is not permitted in a compound literal";
        d.span = cl->lparenSpan;
        curDiagnostics->push_back(std::move(d));
    }
}

void Semantic::onCompoundLiteral(const std::shared_ptr<CompoundLiteral> &cl) {
    if (!cl || !cl->type || !cl->init || !curDiagnostics) return;
    resolveCompoundLiteralType(cl);   // #236, #295
    unbraceStringInitializer(cl->type, cl->init);   // #235
    // #247: a compound literal outside the body of a function has static
    // storage duration (6.5.2.5p5) and is initialized from static data, so its
    // list gets the fully braced form a static object's does (#183, see
    // normalizeBraceElision) before the static-data encoder sees it. One in a
    // function body is automatic and initialized by code that follows brace
    // elision itself.
    if (functionDepth == 0) normalizeBraceElision(cl->type, cl->init, *this);
    else checkEmptyAggregateInit(cl->type, cl->init);   // #317: initialized by code
    // #333: the literal is an object too: static storage (memory 0) outside a
    // function body, automatic storage (the shadow stack, memory 1) inside one.
    if (const auto claim = memspaceOfType(cl->type)) {
        const int c = *claim;
        const int lives = functionDepth == 0 ? 0 : 1;
        if (c != lives) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "a compound literal whose type is claimed for "
                           + (c < 0 ? std::string("different memories") : "memory " + std::to_string(c))
                           + " (wvmcc_memspace) cannot be created here, where it would live in memory "
                           + std::to_string(lives);
            diag.span = cl->span;
            curDiagnostics->push_back(std::move(diag));
        }
    }
    // #226: a compound literal's initializer has the same designator
    // constraints as a declaration's (6.7.9p6, p7): an unknown member, a
    // designator of the wrong kind, a negative or out-of-range index.
    checkDesignatorIndexRanges(cl->type, cl->init, *curDiagnostics, *this);
}

static void recordExprSizeofValues(const ExprPtr &e);   // #322: defined with #246's helpers

void Semantic::onStmt(const StmtPtr &s) {
    if (!s || !curDiagnostics) return;
    // The controlling expression of a selection/iteration statement shall have
    // scalar type (6.8.4.1p1, 6.8.5p2). Reject only a positively non-scalar
    // (struct/union/void) controlling expression; an array or a function
    // decays to a pointer (6.3.2.1p3-4, #319).
    auto checkScalarCtrl = [&](const ExprPtr &cond, const char *what) {
        if (!cond) return;
        auto t = typeOfExpr(cond).type;
        if (tcIsStructOrUnion(t) || tcIsVoid(t)) {
            Diagnostic d; d.severity = Diagnostic::Severity::Error;
            d.message = std::string("controlling expression of '") + what
                      + "' must have scalar type";
            d.span = cond->span;
            curDiagnostics->push_back(std::move(d));
        }
    };
    switch (s->kind) {
        case Stmt::Kind::If:
            checkScalarCtrl(std::static_pointer_cast<IfStmt>(s)->cond, "if");
            break;
        case Stmt::Kind::While:
            checkScalarCtrl(std::static_pointer_cast<WhileStmt>(s)->cond, "while");
            break;
        case Stmt::Kind::DoWhile:
            checkScalarCtrl(std::static_pointer_cast<DoWhileStmt>(s)->cond, "do");
            break;
        case Stmt::Kind::Return: {
            // #320: 6.8.6.4p3, checked by onExpr when it visits the value (the
            // type is computed there; computing it here, before the value is
            // visited, would resolve a compound literal's type early).
            auto rs = std::static_pointer_cast<ReturnStmt>(s);
            if (rs->value.has_value() && *rs->value && curFnReturnType_ && !tcIsVoid(curFnReturnType_))
                pendingReturnValue_ = rs->value->get();
            break;
        }
        case Stmt::Kind::Switch: {   // #317, #322
            auto sw = std::static_pointer_cast<const SwitchStmt>(s);
            // #320: 6.8.4.2p1, the controlling expression shall have integer
            // type; a floating one is reported at the expression.
            // A pointer is not an integer either (A26).
            std::shared_ptr<TypeNode> ct = sw->cond ? typeOfExpr(sw->cond).type : nullptr;
            if ((tcIsKnownFloating(ct) || tcIsPointer(ct))
                && reportedOnce_.insert(sw->cond.get()).second) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "controlling expression of 'switch' must have integer type";
                d.span = sw->cond->span;
                curDiagnostics->push_back(std::move(d));
            }
            pendingSwitches_.emplace_back(sw, switchConversion(*sw));
            break;
        }
        case Stmt::Kind::Case: {
            // #322: give each `sizeof expr` in the label its value, resolving
            // names in this label's scope with onStaticAssert's resolvers
            // (#81); checkSwitchLabels and codegen take the stored value.
            const auto &cs = static_cast<const CaseStmt &>(*s);
            if (!cs.value) break;
            ConstExprEvaluator::ResolverScope resolver(
                [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; },
                [this](const ExprPtr &e) -> std::optional<long long> {
                    if (!e || e->kind != Expr::Kind::Ident) return std::nullopt;
                    auto id = std::dynamic_pointer_cast<IdentifierExpr>(e);
                    if (!id) return std::nullopt;
                    auto it = seenAlign.find(id->name);
                    if (it != seenAlign.end() && it->second.value.has_value())
                        return it->second.value;
                    return std::nullopt;
                });
            recordExprSizeofValues(cs.value);
            break;
        }
        case Stmt::Kind::For: {
            auto fs = std::static_pointer_cast<ForStmt>(s);
            if (fs->cond) checkScalarCtrl(*fs->cond, "for");
            // 6.8.5p3: a declaration in the for clause-1 shall declare only
            // identifiers with storage class auto or register.
            for (const auto& bi : fs->init) {
                if (!std::holds_alternative<DeclarationPtr>(bi->item)) continue;
                auto d = std::get<DeclarationPtr>(bi->item);
                if (d && (d->specifiers.hasStorage(StorageClass::Static)
                          || d->specifiers.hasStorage(StorageClass::Extern)
                          || d->specifiers.hasStorage(StorageClass::ThreadLocal)
                          || d->specifiers.hasStorage(StorageClass::Typedef))) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "declaration in 'for' loop clause-1 may only "
                                   "declare auto or register objects";
                    diag.span = d->span;
                    curDiagnostics->push_back(std::move(diag));
                }
            }
            break;
        }
        default: break;
    }
}

bool Semantic::run(std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!tu_) return true;
    // Collect file-scope names that decay to an address constant (arrays and
    // functions) before any checks, so the static-initializer-constant check
    // can recognise `static int *p = arr;` / `static fn_t f = func;`.
    addressConstantNames_.clear();
    fileScopeThreadLocalNames_.clear();
    tuCallsSetjmp_ = false;   // #323
    longjmpCalls_.clear();
    for (auto &ext : tu_->externals) {
        if (!ext) continue;
        if (auto fd = std::get_if<FunctionDefPtr>(&ext->decl)) {
            if (*fd && (*fd)->declarator) addressConstantNames_.insert(declaratorName((*fd)->declarator));
        } else if (auto dp = std::get_if<DeclarationPtr>(&ext->decl)) {
            if (*dp && (*dp)->declarator) {
                auto k = (*dp)->declarator->kind;
                // #265: a _Thread_local array has thread storage duration, so
                // its decay is not an address constant (6.6p9).
                const bool threadLocal = (*dp)->specifiers.hasStorage(wvmcc::parser::StorageClass::ThreadLocal);
                if ((k == Declarator::Kind::Array && !threadLocal) || k == Declarator::Kind::Function)
                    addressConstantNames_.insert(declaratorName((*dp)->declarator));
                if (threadLocal)
                    fileScopeThreadLocalNames_.insert(declaratorName((*dp)->declarator));   // #259
            }
        }
    }

    // #255: `sizeof expr` in file-scope array bounds and enumerator values,
    // before the checks below evaluate them.
    recordFileScopeSizeofValues();

    // First pass: per-external checks (tags/enums, storage-class constraints,
    // collect internal (static) definitions for duplicate checking)
    internalDefs.clear();
    for (auto &ext : tu_->externals) {
        checkExternal(ext, diagnostics);
    }

    // clear any previous state for external def/use collection
    defCount.clear();
    firstDefSpan.clear();
    tentativeDefs.clear();
    usedNames.clear();
    fileScopeDeclaredSoFar_.clear();
    fileTypedefs_.clear();   // #302
    blockEnumeratorsSoFar_.clear();
    usesBeforeDeclaration_.clear();
    blockLinkageNames_.clear();
    evaluatedUses.clear();
    declaredSignatures.clear();

    // Traverse the whole translation unit to collect defs and uses via ASTVisitor hooks
    // set diagnostics pointer so hooks can emit diagnostics while traversing
    curDiagnostics = &diagnostics;
    traverseTranslationUnit(tu_);
    curDiagnostics = nullptr;

    // Check duplicate external definitions (multiple external defs for same name)
    for (const auto &p : defCount) {
        const auto &name = p.first;
        int count = p.second;
        if (count > 1) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "multiple external definitions for '" + name + "'";
            diag.span = firstDefSpan[name];
            diagnostics.push_back(std::move(diag));
        }
    }

    // C 6.9.2p3: a file-scope `static` tentative definition must not name an
    // incomplete type. Now that the whole TU has been traversed, a tag still
    // absent from structUnionTagDefs is never completed → diagnose.
    for (const auto &p : pendingStaticTentativeTypes_) {
        if (structUnionTagDefs.count(p.tag) == 0) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "tentative definition has incomplete type '"
                + std::string(p.isUnion ? "union " : "struct ") + p.tag + "'";
            diag.span = p.span;
            diagnostics.push_back(std::move(diag));
        }
    }

    // #321 (A46), #329: 6.9.2p3 for a `static` array of unknown size: the
    // declared type of that tentative definition is incomplete, so it is an
    // error even when another declaration of the name gives the size.
    for (const auto &p : pendingStaticArrays_) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "tentative definition of '" + p.name + "' with internal linkage has incomplete array type";
        diag.span = p.span;
        diagnostics.push_back(std::move(diag));
    }
    pendingStaticArrays_.clear();

    // #221: a use of a name declared only further down the TU is a use of an
    // undeclared identifier (6.2.1p7, 6.5.1p2 and its footnote 92), the same
    // error as #215's, at the use. A name declared nowhere is left to the
    // check below.
    for (const auto &u : usesBeforeDeclaration_) {
        const bool declaredLater = defCount.count(u.name) || tentativeDefs.count(u.name)
            || declaredTypeRepr.count(u.name) || functionDecls.count(u.name)
            || enumeratorNames_.count(u.name) || internalDefs.count(u.name);
        if (!declaredLater) continue;
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "use of undeclared identifier '" + u.name + "'";
        diag.span = u.span;
        diagnostics.push_back(std::move(diag));
    }

    // Warn about identifier uses with no external definition in TU
    for (const auto &[name, useSpan] : usedNames) {
        auto it = defCount.find(name);
        int count = (it == defCount.end()) ? 0 : it->second;
        // A tentative definition provides an external definition (it becomes a
        // zero-initialized definition at end of translation unit, 6.9.2p2).
        if (count == 0 && tentativeDefs.find(name) == tentativeDefs.end()) {
            // An enumeration constant is not an object; an internal-linkage
            // (static) definition satisfies uses within this TU. Neither needs
            // an external definition (#27).
            if (enumeratorNames_.count(name) || internalDefs.count(name)) continue;
            // A file-scope declaration means the definition may legitimately
            // live in another TU (every extern function/object would warn
            // otherwise). Only a name with no declaration at all is suspect.
            if (declaredTypeRepr.count(name) || functionDecls.count(name)) continue;
            // Compiler builtins (__builtin_va_start, …) are resolved by
            // codegen and never have a C declaration.
            if (name.rfind("__builtin_", 0) == 0) continue;
            // If all file-scope declarations for this function are inline (no extern),
            // they do not provide an external definition and we should not warn here.
            if (functionDecls.find(name) != functionDecls.end()) {
                const auto &info = functionDecls[name];
                if (info.inlineDecls > 0 && info.externDecls == 0 && info.staticDecls == 0) {
                    continue;
                }
            }
            Diagnostic diag;
            diag.span = useSpan;
            if (blockLinkageNames_.count(name) || name == "__func__") {
                // Declared at block scope with linkage (`extern int x;`,
                // `int g(int);` inside a function): its definition may be in
                // another TU, so this stays a warning. `__func__` is declared
                // implicitly in every function body (6.4.2.2p1; codegen
                // provides it, and <assert.h> uses it); it keeps the warning
                // it had before #215 too.
                diag.severity = Diagnostic::Severity::Warning;
                diag.message = "identifier '" + name + "' used but no external definition in this translation unit";
            } else {
                // #215: no declaration anywhere in the TU. An identifier is a
                // primary expression only once declared (6.5.1p2; C99 removed
                // implicit declarations), so this is an error, at its first
                // use. As a warning, a file-scope initializer such as
                // `= &nosuchvar` compiled to a null pointer.
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "use of undeclared identifier '" + name + "'";
            }
            diagnostics.push_back(std::move(diag));
        }
    }

    // C 6.9p3: an identifier with internal linkage that is used in an
    // expression shall have exactly one external definition in this
    // translation unit. Internal linkage does not reach across TUs, so an
    // undefined `static` function has nowhere it could come from — and the
    // codegen path would otherwise turn the call into an `env.<name>` import,
    // giving the name the external visibility `static` exists to deny.
    for (const auto &[name, useSpan] : evaluatedUses) {
        auto fit = functionDecls.find(name);
        if (fit == functionDecls.end()) continue;
        const auto &info = fit->second;
        if (!info.declaresFunctionType) continue;
        if (info.staticDecls == 0 || info.hasDef) continue;
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "static function '" + name
            + "' is used but never defined in this translation unit";
        diag.span = useSpan;
        diagnostics.push_back(std::move(diag));
    }

    // After traversal, compute inline-only names and emit diagnostics for
    // functions declared inline with extern declarations but lacking a
    // definition in this translation unit.
    inlineOnlyNames.clear();
    for (const auto &p : functionDecls) {
        const auto &name = p.first;
        const auto &info = p.second;
        if (info.totalDecls > 0 && info.inlineDecls > 0 && info.externDecls == 0 && info.staticDecls == 0) {
            inlineOnlyNames.insert(name);
        }
        // If the function has inline declarations and also extern declarations,
        // require a definition in this TU (conservative enforcement)
        if (info.inlineDecls > 0 && info.externDecls > 0 && !info.hasDef) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "function '" + name + "' declared inline with external linkage must be defined in this translation unit";
            // try to provide a span from any prior declaration
            if (declaredSignatures.find(name) != declaredSignatures.end()) {
                // no span available here; emit without span
            }
            diagnostics.push_back(std::move(diag));
        }
    }

    checkLongjmpTagOwner(diagnostics);   // #323

    // Check internal (static) defs for duplicate definitive definitions
    for (const auto &p : internalDefs) {
        // if definitive count >1 we would have emitted earlier while building internalDefs
        (void)p;
    }
    // Determine whether any Error diagnostics were appended by this pass.
    bool hasError = false;
    for (const auto &d : diagnostics) {
        if (d.severity == Diagnostic::Severity::Error) { hasError = true; break; }
    }

    return !hasError;
}

// forward declare helper
static void processTypeSpecifiersForTags(const DeclarationSpecifiers &specs, std::unordered_map<std::string, wvmcc::SourceSpan> &structDefs, std::unordered_map<std::string, wvmcc::SourceSpan> &enumDefs, const SourceSpan &span, std::vector<wvmcc::Diagnostic> &diagnostics, std::unordered_set<const void*> &seenSuDefs, std::unordered_set<const void*> &seenEnumDefs, std::unordered_set<std::string> &enumeratorNames);

void Semantic::checkExternal(const ExternalDeclPtr &e, std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!e) return;
    if (std::holds_alternative<FunctionDefPtr>(e->decl)) {
        auto f = std::get<FunctionDefPtr>(e->decl);
        // record any struct/union/enum definitions appearing in function specifiers
        processTypeSpecifiersForTags(f->specifiers, structUnionTagDefs, enumTagDefs, f->span, diagnostics, seenSuDefs_, seenEnumDefs_, enumeratorNames_);
        checkTagKinds(f->specifiers, f->span, diagnostics);
        checkBitfields(f->specifiers, diagnostics);
        checkMemberArraySizes(f->specifiers, diagnostics);   // #218
        checkMemberVariablyModified(f->specifiers, diagnostics);   // #281
        checkMemberRestrictPointers(f->specifiers, diagnostics);   // #254
        diagnoseRestrictFunctionPointer(f->specifiers, f->declarator, diagnostics);   // #254
        diagnoseUnsignedEnumerators(f->specifiers, diagnostics);   // #321 (A41)
        checkStructMembers(f->specifiers, diagnostics);            // #321 (A42, A43)
        checkMemspaceMembers(f->specifiers, diagnostics);          // #333
        checkMemspaceSignature(f->specifiers, f->declarator, f->span, diagnostics);   // #333
        checkFunction(f, diagnostics);
    } else if (std::holds_alternative<DeclarationPtr>(e->decl)) {
        auto d = std::get<DeclarationPtr>(e->decl);
        // inspect declaration specifiers for tag definitions
        processTypeSpecifiersForTags(d->specifiers, structUnionTagDefs, enumTagDefs, d->span, diagnostics, seenSuDefs_, seenEnumDefs_, enumeratorNames_);
        checkTagKinds(d->specifiers, d->span, diagnostics);
        checkBitfields(d->specifiers, diagnostics);
        checkMemberArraySizes(d->specifiers, diagnostics);   // #218
        checkMemberVariablyModified(d->specifiers, diagnostics);   // #281
        checkMemberRestrictPointers(d->specifiers, diagnostics);   // #254
        diagnoseUnsignedEnumerators(d->specifiers, diagnostics);   // #321 (A41)
        checkDeclaration(d, diagnostics);
    }
}

// Helper to inspect type-specifiers in a declaration or function specifiers to
// record or detect duplicate struct/union and enum tag definitions.
static void processTypeSpecifiersForTags(const DeclarationSpecifiers &specs, std::unordered_map<std::string, wvmcc::SourceSpan> &structDefs, std::unordered_map<std::string, wvmcc::SourceSpan> &enumDefs, const SourceSpan &span, std::vector<wvmcc::Diagnostic> &diagnostics, std::unordered_set<const void*> &seenSuDefs, std::unordered_set<const void*> &seenEnumDefs, std::unordered_set<std::string> &enumeratorNames) {
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
            if (ts.su && ts.su->name) {
                if (ts.su->hasBody) {
                    // Skip if this is a forward reference sharing the same su pointer as
                    // a previously-registered definition (parser reuses the registered pointer).
                    if (seenSuDefs.count(ts.su.get()) > 0) continue;
                    seenSuDefs.insert(ts.su.get());
                    const std::string &tag = *ts.su->name;
                    auto it = structDefs.find(tag);
                    if (it != structDefs.end()) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "duplicate tag definition for '" + tag + "'"; d.span = span; diagnostics.push_back(std::move(d));
                    } else {
                        structDefs[tag] = span;
                    }
                }
            }
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) {
            if (ts.en && ts.en->name) {
                // Pointer-dedup guard mirroring struct/union (#241): the parser's
                // tag registry reuses the same shared_ptr for every reference to an
                // already-defined enum, so without this we'd flag every legitimate
                // use (e.g. `enum E e2 = B;` after `enum E { A,B };`) as a duplicate
                // definition. A true second definition (`enum E { C };`) builds a new
                // EnumSpecifier object with a different pointer and still trips the
                // tag-name check below. Forward references (`enum E e;` before
                // `enum E { A,B };`) are caught at parse time (6.7.2.3p3) and never
                // reach this code path.
                if (!ts.en->hasBody) continue;
                if (seenEnumDefs.count(ts.en.get()) > 0) continue;
                seenEnumDefs.insert(ts.en.get());
                const std::string &tag = *ts.en->name;
                auto it = enumDefs.find(tag);
                if (it != enumDefs.end()) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "duplicate enum tag definition for '" + tag + "'"; d.span = span; diagnostics.push_back(std::move(d));
                } else {
                    enumDefs[tag] = span;
                }
            }
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic) {
            // If this is `_Atomic(inner)`, recurse into inner specs to find any tag definitions
            if (ts.atomicInner) {
                processTypeSpecifiersForTags(*ts.atomicInner, structDefs, enumDefs, span, diagnostics, seenSuDefs, seenEnumDefs, enumeratorNames);
            }
        }
            // If this enum has a body, validate enumerators: duplicate names and constant inits
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) {
                if (ts.en && ts.en->hasBody) {
                    std::unordered_map<std::string, long long> seenVals;
                    long long next = 0;
                    for (const auto &e : ts.en->enumerators) {
                        enumeratorNames.insert(e.name);
                        if (seenVals.find(e.name) != seenVals.end()) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "duplicate enumerator '" + e.name + "'"; d.span = span; diagnostics.push_back(std::move(d));
                            continue;
                        }
                        if (e.value) {
                            auto v = ConstExprEvaluator::evalIntegerConstantExpr(e.value.value());
                            if (!v.has_value()) {
                                Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "enumerator value must be an integer constant expression"; d.span = e.value.value()->span; diagnostics.push_back(std::move(d));
                            } else if (*v < -2147483648LL || *v > 2147483647LL) {
                                // C 6.7.2.2p2: an enumeration constant's value must
                                // be representable as an `int`. (Also catches an
                                // int-typed constant expression that overflows,
                                // 6.6p4 — e.g. `2147483647 + 1`.)
                                Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "enumerator value " + std::to_string(*v) + " is not representable as 'int'"; d.span = e.value.value()->span; diagnostics.push_back(std::move(d));
                            } else {
                                seenVals[e.name] = *v;
                                next = *v + 1;
                            }
                        } else {
                            seenVals[e.name] = next;
                            next++;
                        }
                    }
                }
            }
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic) {
                if (ts.atomicInner) {
                    // validate any enums inside the atomic inner specifier as well
                    for (const auto &its : ts.atomicInner->typeSpecifiers) {
                        if (its.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) {
                            if (its.en && its.en->hasBody) {
                                std::unordered_map<std::string, long long> seenVals;
                                long long next = 0;
                                for (const auto &e : its.en->enumerators) {
                                    enumeratorNames.insert(e.name);
                                    if (seenVals.find(e.name) != seenVals.end()) {
                                        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "duplicate enumerator '" + e.name + "'"; d.span = span; diagnostics.push_back(std::move(d));
                                        continue;
                                    }
                                    if (e.value) {
                                        auto v = ConstExprEvaluator::evalIntegerConstantExpr(e.value.value());
                                        if (!v.has_value()) {
                                            Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "enumerator value must be an integer constant expression"; d.span = e.value.value()->span; diagnostics.push_back(std::move(d));
                                        } else {
                                            seenVals[e.name] = *v;
                                            next = *v + 1;
                                        }
                                    } else {
                                        seenVals[e.name] = next;
                                        next++;
                                    }
                                }
                            }
                        }
                    }
                }
            }
    }
}

void Semantic::checkTagKinds(const DeclarationSpecifiers &specs, const wvmcc::SourceSpan &span, std::vector<wvmcc::Diagnostic> &diagnostics) {
    // Record/verify the kind associated with each *named* struct/union/enum tag.
    // C 6.7.2.3p2: a given tag may not be declared as two different kinds.
    auto note = [&](const std::string &name, char kind, const char *kindWord) {
        if (name.empty()) return;
        auto it = tagKinds_.find(name);
        if (it == tagKinds_.end()) {
            tagKinds_[name] = kind;
            return;
        }
        if (it->second != kind) {
            const char *prevWord = it->second == 's' ? "struct" : (it->second == 'u' ? "union" : "enum");
            Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
            diag.message = std::string("'") + name + "' defined as wrong kind of tag ('"
                           + kindWord + "' but previously declared as '" + prevWord + "')";
            diag.span = span;
            diagnostics.push_back(std::move(diag));
        }
    };
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
            if (ts.su && ts.su->name) {
                bool isUnion = ts.su->kind == StructOrUnionSpecifier::Kind::Union;
                note(*ts.su->name, isUnion ? 'u' : 's', isUnion ? "union" : "struct");
            }
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) {
            if (ts.en && ts.en->name) note(*ts.en->name, 'e', "enum");
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic) {
            if (ts.atomicInner) checkTagKinds(*ts.atomicInner, span, diagnostics);
        }
    }
}

// Width in bits of a (signed/unsigned) integer member type for bit-field
// upper-bound checking, given the LP64 data model. Returns 0 when the type is
// not a recognised integer type (in which case the caller skips the upper
// bound check to stay conservative).
static int bitfieldTypeBits(const DeclarationSpecifiers &specs) {
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    if (specs.typeSpecifiers.empty()) return 32; // bare `int` bit-field
    const auto &ts = specs.typeSpecifiers.front();
    if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::Simple) return 0;
    int longCount = 0; bool hasChar=false, hasShort=false, hasInt=false, hasBool=false;
    for (auto st : ts.simple) {
        switch (st) {
            case S::Char: hasChar = true; break;
            case S::Short: hasShort = true; break;
            case S::Int: hasInt = true; break;
            case S::Long: longCount++; break;
            case S::Bool: hasBool = true; break;
            case S::Signed: case S::Unsigned: break; // signedness: no width effect
            default: return 0; // float/double/void/etc: not a valid bit-field base
        }
    }
    if (hasBool) return 1;
    if (hasChar) return 8;
    if (hasShort) return 16;
    if (longCount >= 1) return 64; // long / long long are 64-bit (LP64)
    if (hasInt || (hasChar==false && hasShort==false)) return 32; // int (incl. signed/unsigned alone)
    return 32;
}

void Semantic::checkMemberArraySizes(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics) {
    std::function<void(const std::shared_ptr<StructOrUnionSpecifier> &)> visit;
    visit = [&](const std::shared_ptr<StructOrUnionSpecifier> &su) {
        if (!su || !su->hasBody) return;
        if (!memberSizesChecked_.insert(su.get()).second) return;   // once per body
        for (const auto &member : su->members) {
            // Nested definitions only (a member that names a tag is not
            // descended into, which also keeps self-reference finite).
            for (const auto &mts : member.specifiers.typeSpecifiers)
                if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && mts.su && mts.su->hasBody)
                    visit(mts.su);
            for (const auto &sd : member.declarators)
                if (sd.declarator) checkArraySizes(sd.declarator, diagnostics);
        }
    };
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) visit(ts.su);
        else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic && ts.atomicInner)
            checkMemberArraySizes(*ts.atomicInner, diagnostics);
    }
}

void Semantic::checkMemberVariablyModified(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics) {
    // A layer of the member's own declarator chain whose bound is `[*]` or not
    // an integer constant expression makes the member's type variably
    // modified (6.7.6p3). A function layer's parameters are full declarators
    // of their own, not part of that chain, so they are not looked into.
    auto isVM = [](const DeclaratorPtr &d) {
        for (auto cur = d; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
            if (cur->kind != Declarator::Kind::Array) continue;
            if (cur->array.isStar) return true;
            if (cur->array.size.has_value() && *cur->array.size
                && !ConstExprEvaluator::isIntegerConstantExpr(*cur->array.size))
                return true;
        }
        return false;
    };
    std::function<void(const std::shared_ptr<StructOrUnionSpecifier> &)> visit;
    visit = [&](const std::shared_ptr<StructOrUnionSpecifier> &su) {
        if (!su || !su->hasBody) return;
        if (!memberVMChecked_.insert(su.get()).second) return;   // once per body
        for (const auto &member : su->members) {
            // Nested definitions only, as checkMemberArraySizes.
            for (const auto &mts : member.specifiers.typeSpecifiers)
                if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && mts.su && mts.su->hasBody)
                    visit(mts.su);
            for (const auto &sd : member.declarators) {
                // #295: a VM typedef-name makes the member variably modified
                // too, with no variable bound in its own declarator.
                if (!sd.declarator || !(isVM(sd.declarator)
                        || ConstExprEvaluator::isVmType(canonicalTypeRepr(member.specifiers, sd.declarator))))
                    continue;
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "member of a structure or union cannot have a variably modified type (C17 6.7.2.1p9, 6.7.6.2p2)";
                // At the member's name, past any `*` or `(`, as host cc.
                DeclaratorPtr id = sd.declarator;
                while (id && id->kind != Declarator::Kind::Identifier && id->inner.has_value())
                    id = id->inner.value();
                diag.span = (id && id->kind == Declarator::Kind::Identifier && id->nameSpan)
                    ? *id->nameSpan : sd.declarator->span;
                diagnostics.push_back(std::move(diag));
            }
        }
    };
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) visit(ts.su);
        else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic && ts.atomicInner)
            checkMemberVariablyModified(*ts.atomicInner, diagnostics);
    }
}

void Semantic::checkMemberRestrictPointers(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics) {
    std::function<void(const std::shared_ptr<StructOrUnionSpecifier> &)> visit;
    visit = [&](const std::shared_ptr<StructOrUnionSpecifier> &su) {
        if (!su || !su->hasBody) return;
        if (!memberRestrictChecked_.insert(su.get()).second) return;   // once per body
        for (const auto &member : su->members) {
            // Nested definitions only, as checkMemberArraySizes.
            for (const auto &mts : member.specifiers.typeSpecifiers)
                if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && mts.su && mts.su->hasBody)
                    visit(mts.su);
            for (const auto &sd : member.declarators) {
                if (sd.declarator) diagnoseRestrictNonPointer(member.specifiers, diagnostics);   // #260
                if (sd.declarator) diagnoseRestrictFunctionPointer(member.specifiers, sd.declarator, diagnostics);
            }
        }
    };
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) visit(ts.su);
        else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic && ts.atomicInner)
            checkMemberRestrictPointers(*ts.atomicInner, diagnostics);
    }
}

void Semantic::checkBitfields(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics) {
    // #252: each body is checked once (bitfieldsChecked_), however many
    // declarations name it; this also guards against cycles in self-/
    // mutually-referential aggregates (e.g. `struct node { struct node *next; }`).
    std::function<void(const std::shared_ptr<StructOrUnionSpecifier> &)> visitSU;
    visitSU = [&](const std::shared_ptr<StructOrUnionSpecifier> &su) {
        if (!su || !su->hasBody) return;
        if (!bitfieldsChecked_.insert(su.get()).second) return;   // once per body
        for (const auto &member : su->members) {
            // Recurse only into *nested* aggregate definitions (a member whose
            // specifier itself carries a body — e.g. an anonymous nested
            // struct/union). A member that merely *references* a tag (such as a
            // pointer `struct node *next`) is not descended into: doing so would
            // loop forever on self-/mutually-referential types.
            for (const auto &mts : member.specifiers.typeSpecifiers) {
                if (mts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion
                    && mts.su && mts.su->hasBody)
                    visitSU(mts.su);
            }
            // C 6.7.2.1p5: a bit-field's type shall be a (qualified or
            // unqualified) version of _Bool, signed int, unsigned int, or some
            // other implementation-defined type. We only positively reject a
            // floating-point base type (float/double), which is never allowed;
            // other integer-ish types are left accepted to avoid false
            // positives on implementation-defined extensions.
            bool memberIsFloat = false;
            if (!member.specifiers.typeSpecifiers.empty()
                && member.specifiers.typeSpecifiers.front().kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) {
                using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                for (auto st : member.specifiers.typeSpecifiers.front().simple) {
                    if (st == S::Float || st == S::Double) { memberIsFloat = true; break; }
                }
            }
            for (const auto &sd : member.declarators) {
                if (!sd.bitfieldWidth.has_value() || !sd.bitfieldWidth.value()) continue;
                auto widthExpr = sd.bitfieldWidth.value();
                // #252: as host cc, at a named bit-field's name, else at the
                // member declaration's type specifier; the width only when it
                // is not an integer constant expression.
                SourceSpan at = widthExpr->span;
                {
                    DeclaratorPtr id = sd.declarator;
                    while (id && id->kind != Declarator::Kind::Identifier && id->inner.has_value())
                        id = id->inner.value();
                    if (id && id->kind == Declarator::Kind::Identifier && id->nameSpan) at = *id->nameSpan;
                    else if (!sd.declarator && member.span) at = *member.span;
                }
                if (memberIsFloat) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "bit-field has non-integral type";
                    diag.span = at;
                    diagnostics.push_back(std::move(diag));
                    continue;
                }
                auto v = ConstExprEvaluator::evalIntegerConstantExpr(widthExpr);
                if (!v.has_value()) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "bit-field width is not an integer constant expression";
                    diag.span = widthExpr->span;
                    diagnostics.push_back(std::move(diag));
                    continue;
                }
                long long w = *v;
                bool named = sd.declarator && !sd.declarator->id.name.empty();
                if (w < 0) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "bit-field has negative width";
                    diag.span = at;
                    diagnostics.push_back(std::move(diag));
                    continue;
                }
                if (w == 0 && named) {
                    // A zero-width bit-field shall have no declarator (C 6.7.2.1p4).
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "named bit-field has zero width";
                    diag.span = at;
                    diagnostics.push_back(std::move(diag));
                    continue;
                }
                int bits = bitfieldTypeBits(member.specifiers);
                if (bits > 0 && w > bits) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "width of bit-field exceeds width of its type";
                    diag.span = at;
                    diagnostics.push_back(std::move(diag));
                }
            }
        }
    };
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su)
            visitSU(ts.su);
        else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic && ts.atomicInner)
            checkBitfields(*ts.atomicInner, diagnostics);
    }
}

// #246: store the value of each `sizeof expr` in `e` (and in the
// initializers of compound literals inside it), evaluated under the type
// resolver the caller installed. Code generation folds a file-scope
// initializer with ConstExprEvaluator and no resolver, which cannot type an
// expression operand; it uses the stored value instead. Inner operands are
// visited first, so an outer sizeof can use an inner one's value.
static void recordInitSizeofValues(const InitializerPtr &init);
static void recordExprSizeofValues(const ExprPtr &e) {
    if (!e) return;
    switch (e->kind) {
        case Expr::Kind::Sizeof: {
            auto so = std::static_pointer_cast<SizeofExpr>(e);
            if (!so->expr) return;   // sizeof(type-name) needs no resolver
            recordExprSizeofValues(so->expr);
            if (auto v = ConstExprEvaluator::evalIntegerConstantExpr(e)) so->constValue = *v;
            return;
        }
        case Expr::Kind::Unary:
            recordExprSizeofValues(std::static_pointer_cast<UnaryExpr>(e)->rhs);
            return;
        case Expr::Kind::PostfixUnary:
            recordExprSizeofValues(std::static_pointer_cast<PostfixUnaryExpr>(e)->base);
            return;
        case Expr::Kind::Cast:
            recordExprSizeofValues(std::static_pointer_cast<CastExpr>(e)->expr);
            return;
        case Expr::Kind::Binary: {
            auto be = std::static_pointer_cast<BinaryExpr>(e);
            recordExprSizeofValues(be->lhs);
            recordExprSizeofValues(be->rhs);
            return;
        }
        case Expr::Kind::Ternary: {
            auto te = std::static_pointer_cast<TernaryExpr>(e);
            recordExprSizeofValues(te->cond);
            recordExprSizeofValues(te->thenExpr);
            recordExprSizeofValues(te->elseExpr);
            return;
        }
        case Expr::Kind::Call: {
            auto ce = std::static_pointer_cast<CallExpr>(e);
            recordExprSizeofValues(ce->callee);
            for (const auto &a : ce->args) recordExprSizeofValues(a);
            return;
        }
        case Expr::Kind::Member:
            recordExprSizeofValues(std::static_pointer_cast<MemberExpr>(e)->base);
            return;
        case Expr::Kind::Index: {
            auto ie = std::static_pointer_cast<IndexExpr>(e);
            recordExprSizeofValues(ie->base);
            recordExprSizeofValues(ie->index);
            return;
        }
        case Expr::Kind::CompoundLiteral:
            recordInitSizeofValues(std::static_pointer_cast<CompoundLiteral>(e)->init);
            return;
        case Expr::Kind::GenericSelection: {
            auto ge = std::static_pointer_cast<GenericSelectionExpr>(e);
            recordExprSizeofValues(ge->controlling);
            for (const auto &a : ge->assocs) recordExprSizeofValues(a.expr);
            return;
        }
        default:
            return;
    }
}
static void recordInitSizeofValues(const InitializerPtr &init) {
    if (!init) return;
    if (init->kind == Initializer::Kind::Expr) { recordExprSizeofValues(init->expr); return; }
    for (const auto &cl : init->clauses) {
        for (const auto &ds : cl.designators)
            if (ds.kind == Designator::Kind::Index && ds.index) recordExprSizeofValues(*ds.index);
        recordInitSizeofValues(cl.init);
    }
}

// #255: `sizeof expr` is an integer constant expression (6.6p6), so at file
// scope it may be an array bound (6.7.6.2p4) or an enumerator's value
// (6.7.2.2p2). The checks in run() and code generation evaluate those with
// ConstExprEvaluator and no type resolver, which cannot size an expression
// operand, and the parser computed each enumerator's value (and folded its
// uses to it) the same way. So, before those checks, walk the file-scope
// declarations in source order with a resolver (typeOfExpr, as #267 does at
// block scope), recording each name's type as it is declared: store the
// value of each `sizeof expr` in an array bound (of the declarator, and of
// struct/union members) in SizeofExpr::constValue (#246), and recompute each
// enumerator in order (6.7.2.2p3), rewriting the literals its uses were
// folded to; a later enumerator or bound refers to it through those, so it
// sees the corrected value. Where the recomputation fails, the parser's
// value is kept and the checks report it as before.
static void recordDeclaratorBoundSizeofValues(const DeclaratorPtr &decl) {
    for (DeclaratorPtr cur = decl; cur; cur = cur->inner.has_value() ? cur->inner.value() : nullptr)
        if (cur->kind == Declarator::Kind::Array && cur->array.size.has_value())
            recordExprSizeofValues(cur->array.size.value());
}

void Semantic::recordSpecifierSizeofValues(const DeclarationSpecifiers &specs) {
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum && ts.en && ts.en->hasBody) {
            if (!sizeofRecordedBodies_.insert(ts.en.get()).second) continue;
            long long next = 0;
            for (const auto &e : ts.en->enumerators) {
                long long val = next;
                if (e.value) {
                    recordExprSizeofValues(*e.value);
                    if (auto v = ConstExprEvaluator::evalIntegerConstantExpr(*e.value)) val = *v;
                }
                if (e.foldedUses)
                    for (const auto &u : *e.foldedUses)
                        if (auto il = std::dynamic_pointer_cast<IntegerLiteral>(u)) il->value = val;
                fileScopeEnumValues_[e.name] = val;
                next = val + 1;
            }
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su && ts.su->hasBody) {
            if (!sizeofRecordedBodies_.insert(ts.su.get()).second) continue;
            for (const auto &m : ts.su->members) {
                recordSpecifierSizeofValues(m.specifiers);
                for (const auto &sd : m.declarators)
                    if (sd.declarator) recordDeclaratorBoundSizeofValues(sd.declarator);
            }
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic && ts.atomicInner) {
            recordSpecifierSizeofValues(*ts.atomicInner);
        }
    }
}

void Semantic::recordFileScopeSizeofValues() {
    ConstExprEvaluator::ResolverScope resolver(
        [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; });
    // typeOfExpr finds a file-scope name's type in declaredTypeRepr, which the
    // traversal in run() fills later; fill it here as the walk declares each
    // name, then give it back as it was.
    auto savedTypes = declaredTypeRepr;
    for (const auto &ext : tu_->externals) {
        if (!ext) continue;
        const DeclarationSpecifiers *specs = nullptr;
        DeclaratorPtr decl;
        bool isTypedef = false;
        if (auto fd = std::get_if<FunctionDefPtr>(&ext->decl)) {
            if (!*fd) continue;
            specs = &(*fd)->specifiers;
            decl = (*fd)->declarator;
        } else if (auto dp = std::get_if<DeclarationPtr>(&ext->decl)) {
            if (!*dp) continue;
            specs = &(*dp)->specifiers;
            decl = (*dp)->declarator;
            isTypedef = (*dp)->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef);
        } else {
            continue;
        }
        recordSpecifierSizeofValues(*specs);
        if (!decl) continue;
        recordDeclaratorBoundSizeofValues(decl);
        std::string name = declaratorName(decl);
        if (!name.empty() && !isTypedef)
            if (auto t = canonicalTypeRepr(*specs, decl)) declaredTypeRepr[name] = t;
    }
    declaredTypeRepr = std::move(savedTypes);
}

// ---- #321: declaration constraints shared by file and block scope --------

namespace {
// The tag of a struct/union type for a message: "struct U", "union U".
std::string suTagText(const std::shared_ptr<StructOrUnionSpecifier> &su) {
    std::string k = su && su->kind == StructOrUnionSpecifier::Kind::Union ? "union" : "struct";
    if (su && su->name) return k + " " + *su->name;
    return k;
}
// A member of incomplete array type (`int a[];`) is a flexible array member.
bool isUnknownSizeArray(const std::shared_ptr<TypeNode> &t) {
    auto u = unqualified(t);
    return u && u->kind == TypeNode::Kind::Array && !u->sizeExpr.has_value() && !u->arrayIsStar;
}
} // namespace

long long Semantic::naturalAlignment(const TypeNodePtr &t) const {
    if (!t) return 0;
    auto ae = std::make_shared<AlignOfExpr>();
    ae->kind = Expr::Kind::AlignOf;
    ae->type = t;
    ConstExprEvaluator::ResolverScope resolver(
        [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; });
    auto *out = curDiagnostics;
    const_cast<Semantic *>(this)->curDiagnostics = nullptr;
    auto v = ConstExprEvaluator::evalIntegerConstantExpr(ae);
    const_cast<Semantic *>(this)->curDiagnostics = out;
    return v.has_value() && *v > 0 ? *v : 0;
}

void Semantic::diagnoseWeakAlignment(const DeclarationSpecifiers &specs, const TypeNodePtr &t,
                                     const wvmcc::SourceSpan &span,
                                     std::vector<wvmcc::Diagnostic> &diagnostics) const {
    // 6.7.5p4: the strictest of a declaration's alignment specifiers shall not
    // be weaker than the alignment its type requires. `_Alignas(0)` has no
    // effect (6.7.5p6); a value that is not a valid alignment is reported by
    // the power-of-two check, and one that cannot be evaluated is not judged.
    if (specs.alignExprs.empty()) return;
    long long strictest = 0;
    for (const auto &ae : specs.alignExprs) {
        if (!ae) return;
        auto v = ConstExprEvaluator::evalIntegerConstantExpr(ae);
        if (!v.has_value() || *v < 0 || (*v > 0 && (*v & (*v - 1)) != 0)) return;
        strictest = std::max(strictest, *v);
    }
    if (strictest == 0) return;
    const long long natural = naturalAlignment(t);
    if (natural > 0 && strictest < natural) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "requested alignment " + std::to_string(strictest)
            + " is less than the type's natural alignment " + std::to_string(natural);
        diag.span = span;
        diagnostics.push_back(std::move(diag));
    }
}

void Semantic::diagnoseUnsignedEnumerator(const ExprPtr &value, long long v,
                                          std::vector<wvmcc::Diagnostic> &diagnostics) {
    // 6.7.2.2p2: a value of unsigned type that reads as a negative long long
    // (`0xFFFFFFFFFFFFFFFFull`) is above LLONG_MAX, so not an int. Values below
    // INT_MIN are already reported by the range check.
    // The evaluator's type, not typeOfExpr's: the latter types every integer
    // literal as int.
    if (!value || v >= 0 || v < -2147483648LL) return;
    if (ConstExprEvaluator::integerConstantExprIsUnsigned(value) != std::optional<bool>(true)) return;
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = "enumerator value " + std::to_string(static_cast<unsigned long long>(v))
        + " is not representable as 'int'";
    diag.span = value->span;
    diagnostics.push_back(std::move(diag));
}

void Semantic::diagnoseUnsignedEnumerators(const DeclarationSpecifiers &specs,
                                           std::vector<wvmcc::Diagnostic> &diagnostics) {
    for (const auto &ts : specs.typeSpecifiers) {
        if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::Enum || !ts.en || !ts.en->hasBody) continue;
        if (!enumRangeChecked_.insert(ts.en.get()).second) continue;
        for (const auto &e : ts.en->enumerators) {
            if (!e.value || !*e.value) continue;
            if (auto v = ConstExprEvaluator::evalIntegerConstantExpr(*e.value))
                diagnoseUnsignedEnumerator(*e.value, *v, diagnostics);
        }
    }
}

void Semantic::diagnoseStringArrayInit(const TypeNodePtr &type, const InitializerPtr &init,
                                       std::vector<wvmcc::Diagnostic> &diagnostics) const {
    // 6.7.9p14/p15: a character string literal (or u8) initializes an array of
    // character type; L, u and U literals an array of wchar_t (int), char16_t
    // (unsigned short) and char32_t (unsigned int). 6.7.9p2/p14: the literal's
    // characters, its terminating null aside, fit in the array.
    auto t = unqualified(type);
    if (!t || t->kind != TypeNode::Kind::Array || !init || init->kind != Initializer::Kind::Expr
        || !init->expr || init->expr->kind != Expr::Kind::String)
        return;
    auto sl = std::static_pointer_cast<StringLiteral>(init->expr);
    auto elem = unqualified(t->element);
    const int kind = tcArithKind(elem);
    if (kind < 0) return;   // not a classifiable arithmetic element: not judged
    const bool charElem = kind == 4 || kind == 5 || kind == 6;
    bool matches;
    if (sl->elemSize == 1) matches = charElem;
    else if (sl->prefix == 'L') matches = kind == 14;   // int
    else if (sl->prefix == 'u') matches = kind == 13;   // unsigned short
    else if (sl->prefix == 'U') matches = kind == 15;   // unsigned int
    else return;
    if (!matches) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = sl->elemSize == 1
            ? "a string literal can only initialize an array of character type"
            : "a wide string literal can only initialize an array of its element type";
        diag.span = sl->span;
        diagnostics.push_back(std::move(diag));
        return;
    }
    if (!t->sizeExpr.has_value() || !*t->sizeExpr) return;
    auto n = ConstExprEvaluator::evalIntegerConstantExpr(*t->sizeExpr);
    if (!n.has_value() || *n < 0) return;
    if (sl->elementCount() > static_cast<size_t>(*n)) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "initializer-string for array is too long ("
            + std::to_string(sl->elementCount()) + " characters for " + std::to_string(*n) + " elements)";
        diag.span = sl->span;
        diagnostics.push_back(std::move(diag));
    }
}

// #321 (A33), #330: 6.7.6.2p1, `static` and type qualifiers in an array
// declarator are only for a function parameter. For a declarator that is not a
// parameter's, each is reported once, at its first array layer.
static void diagnoseNonParamArrayQualifiers(const DeclaratorPtr &decl, std::vector<wvmcc::Diagnostic> &diagnostics) {
    bool staticSeen = false, qualSeen = false;
    for (DeclaratorPtr cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind != Declarator::Kind::Array) continue;
        if (cur->array.isStatic && !staticSeen) {
            staticSeen = true;
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "'static' in an array declarator is only allowed in a function parameter";
            diag.span = cur->span;
            diagnostics.push_back(std::move(diag));
        }
        if (cur->array.qual != TypeQualifier::None && !qualSeen) {
            qualSeen = true;
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            diag.message = "type qualifiers in an array declarator are only allowed in a function parameter";
            diag.span = cur->span;
            diagnostics.push_back(std::move(diag));
        }
    }
}

void Semantic::checkFunctionDeclarators(const DeclaratorPtr &decl, bool definition,
                                        std::vector<wvmcc::Diagnostic> &diagnostics) {
    auto report = [&](const std::string &msg, const wvmcc::SourceSpan &span) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = msg;
        diag.span = span;
        diagnostics.push_back(std::move(diag));
    };
    for (DeclaratorPtr cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind != Declarator::Kind::Function) continue;
        // The layer a definition defines is the one around the identifier.
        DeclaratorPtr in = cur->inner.has_value() ? *cur->inner : nullptr;
        while (in && in->kind == Declarator::Kind::Nested && in->inner.has_value()) in = *in->inner;
        const bool definedLayer = definition && in && in->kind == Declarator::Kind::Identifier;
        // 6.7.6.3p3: an identifier list is only for a function definition.
        if (!cur->function.identifierList.empty() && !definedLayer)
            report("a parameter identifier list may only appear in a function definition", cur->span);
        const auto &params = cur->function.params;
        for (const auto &p : params) {
            const wvmcc::SourceSpan span = p.declarator ? p.declarator->span : cur->span;
            // #332: 6.7.2p2, at least one type specifier; C17 has no implicit int.
            if (p.specifiers.typeSpecifiers.empty())
                report("type specifier missing in declaration (no implicit int in C17)", span);
            // 6.7.6.3p2: `register` is the only storage-class specifier a
            // parameter may have.
            const auto &ps = p.specifiers;
            if (ps.hasStorage(StorageClass::Static) || ps.hasStorage(StorageClass::Extern)
                || ps.hasStorage(StorageClass::Auto) || ps.hasStorage(StorageClass::ThreadLocal)
                || ps.hasStorage(StorageClass::Typedef)) {
                const char *name = p.specifiers.hasStorage(StorageClass::Static) ? "static"
                    : p.specifiers.hasStorage(StorageClass::Extern) ? "extern"
                    : p.specifiers.hasStorage(StorageClass::Auto) ? "auto"
                    : p.specifiers.hasStorage(StorageClass::ThreadLocal) ? "_Thread_local"
                    : "typedef";
                report(std::string("invalid storage-class specifier '") + name + "' on a parameter", span);
            }
            // 6.7.6.3p10: `void` as a parameter is only the sole, unnamed one.
            if (params.size() > 1) {
                bool plainVoid = false;
                for (const auto &ts : p.specifiers.typeSpecifiers)
                    if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple && ts.simple.size() == 1
                        && ts.simple[0] == DeclarationSpecifiers::SimpleTypeSpecifier::Void)
                        plainVoid = true;
                // Any pointer, array or function layer derives another type.
                for (DeclaratorPtr l = p.declarator; plainVoid && l; l = l->inner.has_value() ? *l->inner : nullptr)
                    if (l->kind == Declarator::Kind::Pointer || l->kind == Declarator::Kind::Array
                        || l->kind == Declarator::Kind::Function)
                        plainVoid = false;
                if (plainVoid)
                    report("'void' must be the first and only parameter if specified", span);
            }
            // #330: 6.7.6.2p1, `static` and type qualifiers in an array
            // declarator only in the parameter's outermost derivation. Layers
            // in derivation order, outermost first (as buildTypeFromDeclaration).
            if (p.declarator) {
                std::vector<DeclaratorPtr> layers;
                for (DeclaratorPtr l = p.declarator; l; l = l->inner.has_value() ? *l->inner : nullptr)
                    layers.push_back(l);
                reverseTopArrayRun(layers);
                bool outermost = true, staticSeen = false, qualSeen = false;
                for (const auto &l : layers) {
                    if (l->kind == Declarator::Kind::Identifier || l->kind == Declarator::Kind::Nested) continue;
                    if (l->kind == Declarator::Kind::Array && !outermost) {
                        if (l->array.isStatic && !staticSeen) {
                            staticSeen = true;
                            report("'static' in an array declarator is only allowed in the outermost array type "
                                   "derivation of a function parameter", l->span);
                        }
                        if (l->array.qual != TypeQualifier::None && !qualSeen) {
                            qualSeen = true;
                            report("type qualifiers in an array declarator are only allowed in the outermost array "
                                   "type derivation of a function parameter", l->span);
                        }
                    }
                    outermost = false;
                }
            }
            if (p.declarator) checkFunctionDeclarators(p.declarator, false, diagnostics);
        }
    }
}

void Semantic::checkStructMembers(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics) {
    auto report = [&](const std::string &msg, const wvmcc::SourceSpan &span) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = msg;
        diag.span = span;
        diagnostics.push_back(std::move(diag));
    };
    // Whether a struct ends in a flexible array member, or a union has (possibly
    // recursively) a member that is such a struct (6.7.2.1p3).
    std::function<bool(const std::shared_ptr<StructOrUnionSpecifier> &, int)> hasFlexible;
    hasFlexible = [&](const std::shared_ptr<StructOrUnionSpecifier> &su, int depth) -> bool {
        if (!su || !su->hasBody || depth > 32) return false;
        if (su->kind == StructOrUnionSpecifier::Kind::Struct) {
            if (su->members.empty() || su->members.back().declarators.empty()) return false;
            const auto &m = su->members.back();
            const auto &sd = m.declarators.back();
            return sd.declarator && isUnknownSizeArray(canonicalTypeRepr(m.specifiers, sd.declarator));
        }
        for (const auto &m : su->members)
            for (const auto &sd : m.declarators) {
                if (!sd.declarator) continue;
                auto t = unqualified(canonicalTypeRepr(m.specifiers, sd.declarator));
                if (tcIsStructOrUnion(t) && t->su != su && hasFlexible(t->su, depth + 1)) return true;
            }
        return false;
    };
    std::function<void(const DeclarationSpecifiers &)> visit;
    visit = [&](const DeclarationSpecifiers &sp) {
        for (const auto &ts : sp.typeSpecifiers) {
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic && ts.atomicInner) {
                visit(*ts.atomicInner);
                continue;
            }
            if (ts.kind != DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion || !ts.su || !ts.su->hasBody)
                continue;
            const auto &su = ts.su;
            if (!structMembersChecked_.insert(su.get()).second) continue;
            const bool isStruct = su->kind == StructOrUnionSpecifier::Kind::Struct;
            size_t named = 0;
            for (const auto &m : su->members)
                for (const auto &sd : m.declarators)
                    if (sd.declarator && !declaratorName(sd.declarator).empty()) ++named;
            for (size_t mi = 0; mi < su->members.size(); ++mi) {
                const auto &m = su->members[mi];
                visit(m.specifiers);   // a struct/union defined inside this one
                // #332: 6.7.2p2, at least one type specifier; C17 has no implicit int.
                if (m.specifiers.typeSpecifiers.empty()) {
                    const DeclaratorPtr first = m.declarators.empty() ? nullptr : m.declarators.front().declarator;
                    report("type specifier missing in declaration (no implicit int in C17)",
                           first ? first->span : m.span.value_or(wvmcc::SourceSpan{}));
                }
                for (size_t di = 0; di < m.declarators.size(); ++di) {
                    const auto &sd = m.declarators[di];
                    if (!sd.declarator) continue;
                    diagnoseNonParamArrayQualifiers(sd.declarator, diagnostics);   // #330
                    const std::string name = declaratorName(sd.declarator);
                    const wvmcc::SourceSpan span = sd.declarator->span;
                    const auto t = canonicalTypeRepr(m.specifiers, sd.declarator);
                    const auto u = unqualified(t);
                    if (!u) continue;
                    const bool last = mi + 1 == su->members.size() && di + 1 == m.declarators.size();
                    if (u->kind == TypeNode::Kind::Function) {
                        report("field '" + name + "' declared as a function", span);
                        continue;
                    }
                    if (isUnknownSizeArray(u)) {
                        if (!isStruct)
                            report("flexible array member '" + name + "' in a union", span);
                        else if (!last)
                            report("flexible array member '" + name + "' is not the last member of the struct", span);
                        else if (named < 2)
                            report("flexible array member '" + name + "' in a struct with no other named member", span);
                        continue;
                    }
                    if (tcIsVoid(u)) {
                        report("field '" + name + "' has incomplete type 'void'", span);
                        continue;
                    }
                    // The element of an array member, or the member itself.
                    auto elemOf = u;
                    bool isArray = false;
                    while (elemOf && elemOf->kind == TypeNode::Kind::Array) {
                        isArray = true;
                        elemOf = unqualified(elemOf->element);
                    }
                    if (tcIsStructOrUnion(elemOf) && elemOf->su && elemOf->su != su) {
                        const auto &msu = elemOf->su;
                        // The parser completes a forward-declared tag in place;
                        // #328: a body completed after this member was parsed
                        // did not make the type complete at the member.
                        if (!msu->hasBody
                            || (m.parseSeq != 0 && msu->completedSeq != 0 && msu->completedSeq > m.parseSeq)) {
                            report("field '" + name + "' has incomplete type '" + suTagText(msu) + "'", span);
                            continue;
                        }
                        // 6.7.2.1p3: a struct with a flexible array member (or a
                        // union holding one) is not a member of a struct, nor an
                        // element of an array.
                        if ((isStruct || isArray) && hasFlexible(msu, 0))
                            report("field '" + name + "' of type '" + suTagText(msu)
                                   + "' with a flexible array member may not be "
                                   + (isArray ? "an array element" : "a member of a struct"), span);
                    }
                    if (!sd.bitfieldWidth.has_value())
                        diagnoseWeakAlignment(m.specifiers, t, span, diagnostics);   // 6.7.5p4
                }
            }
        }
    };
    visit(specs);
}

void Semantic::checkDeclarationConstraints(const DeclarationPtr &d, std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!d || !d->declarator) return;
    auto report = [&](const std::string &msg, const wvmcc::SourceSpan &span) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = msg;
        diag.span = span;
        diagnostics.push_back(std::move(diag));
    };
    const auto &specs = d->specifiers;
    const bool isTypedef = specs.hasStorage(StorageClass::Typedef);
    const bool isFunction = isFunctionDeclarator(d->declarator);
    // #321 (A31): 6.7.2p2, at least one type specifier; C17 has no implicit int.
    if (specs.typeSpecifiers.empty())
        report("type specifier missing in declaration (no implicit int in C17)", d->span);
    // 6.7.2p2: the type-specifier multiset must be a valid combination.
    if (std::string msg = invalidSimpleTypeMultiset(specs); !msg.empty())
        report(msg, d->span);
    // 6.7.6.2p1 / 6.7.6.3p1: no function returning array/function, no array of
    // functions. #321 (A34, A35): also when a typedef-name supplies the
    // function or array type the declarator derives from.
    if (std::string msg = illegalFuncArrayCombo(d->declarator); !msg.empty()) {
        report(msg, d->declarator->span);
    } else {
        bool viaTypedef = false;
        for (const auto &ts : specs.typeSpecifiers)
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName) viaTypedef = true;
        for (auto cur = viaTypedef ? unqualified(canonicalTypeRepr(specs, d->declarator)) : nullptr; cur; ) {
            if (cur->kind == TypeNode::Kind::Pointer) { cur = unqualified(cur->pointee); continue; }
            if (cur->kind != TypeNode::Kind::Array && cur->kind != TypeNode::Kind::Function) break;
            auto inner = unqualified(cur->element);
            if (cur->kind == TypeNode::Kind::Array && inner && inner->kind == TypeNode::Kind::Function) {
                report("array element type may not be a function type", d->declarator->span);
                break;
            }
            if (cur->kind == TypeNode::Kind::Function && inner
                && (inner->kind == TypeNode::Kind::Array || inner->kind == TypeNode::Kind::Function)) {
                report(inner->kind == TypeNode::Kind::Array ? "function return type may not be an array type"
                                                            : "function return type may not be a function type",
                       d->declarator->span);
                break;
            }
            cur = inner;
        }
    }
    // 6.7.4p2: function specifiers (inline, _Noreturn) shall appear only in a
    // function declaration. Applying one to an object is a constraint violation.
    if (specs.funcSpecFlags != FunctionSpecifier::None && !isFunction && !isTypedef)
        report("function specifier may not appear on a non-function declaration", d->span);
    // 6.7.5p2: an alignment specifier (_Alignas) shall not be applied to a
    // typedef (nor a bit-field, function, parameter, or register object).
    if ((!specs.alignExprs.empty() || !specs.alignSpec.empty())
        && (isTypedef || specs.hasStorage(StorageClass::Register) || isFunction))
        report("_Alignas may not be applied to a typedef, function, or register object", d->span);
    // 6.7.5p3: an alignment specifier's value shall be a valid alignment — a
    // nonnegative integral power of two. `_Alignas(0)` has no effect; anything
    // else that we can evaluate to a non-power-of-two is a constraint violation.
    for (const auto &ae : specs.alignExprs) {
        if (!ae) continue;
        auto v = ConstExprEvaluator::evalIntegerConstantExpr(ae);
        if (!v.has_value()) continue;                 // unevaluable: don't guess
        long long a = *v;
        if (a < 0 || (a > 0 && (a & (a - 1)) != 0))
            report("requested alignment is not a positive power of two", d->span);
    }
    if (!isTypedef && !isFunction) {
        auto t = canonicalTypeRepr(specs, d->declarator);
        // #321 (A32b): 6.7.5p4, not weaker than the type's own alignment.
        diagnoseWeakAlignment(specs, t, d->span, diagnostics);
        // #321 (A44): 6.7p7, an object declared without linkage has a complete
        // type; at file scope a non-extern `void v;` is a definition of an
        // object of type void.
        if (!specs.hasStorage(StorageClass::Extern) && tcIsVoid(unqualified(t)))
            report("variable has incomplete type 'void'", d->declarator->span);
    }
    // #321 (A33), #330: 6.7.6.2p1, `static` and type qualifiers in an array
    // declarator only in a parameter declaration (parameters are not on this chain).
    diagnoseNonParamArrayQualifiers(d->declarator, diagnostics);
    // #321 (A36-A38 and the rest of 6.7.6.3p2/p10).
    checkFunctionDeclarators(d->declarator, false, diagnostics);
}

void Semantic::checkDeclaration(const DeclarationPtr &d, std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!d) return;
    // Struct/union body constraints apply even to a bare type definition with no
    // declarator (`struct node { struct node next; };`), so check before the
    // no-declarator early return.
    checkStructSelfContainment(d->specifiers, d->span, diagnostics);
    checkStructMembers(d->specifiers, diagnostics);   // #321 (A42, A43, A32b)
    checkMemspaceMembers(d->specifiers, diagnostics);   // #333
    checkMemspaceDeclaration(d, /*fileScope=*/true, diagnostics);   // #333
    if (!d->declarator) {
        if (verbose_) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Warning;
            diag.message = "declaration without declarator";
            diag.span = d->span;
            diagnostics.push_back(std::move(diag));
        }
        return;
    }
    checkMemidxAttribute(d, /*fileScope=*/true, diagnostics);   // #323
    // Qualifying a function type is undefined (C 6.7.3.10). A qualifier in the
    // declaration-specifiers qualifies the type the *specifiers* name, not
    // whatever the declarator derives from it — so `const char *f(void);`
    // qualifies the return type and is fine, while a specifier-list that names
    // a function type (only a typedef-name can) is qualified whatever the
    // declarator does: `const F g;` and `const F *p;` alike.
    if (d->specifiers.typeQualFlags != TypeQualifier::None
        && specifiersNameFunctionType(d->specifiers)) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "type qualifiers on function type are undefined behavior";
        diag.span = d->span;
        diagnostics.push_back(std::move(diag));
    }
    if (declaratorName(d->declarator).empty()) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "unnamed declarator";
        diag.span = d->declarator->span;
        diagnostics.push_back(std::move(diag));
    }
    // #321: the constraints shared with block scope (type specifiers,
    // function/array derivations, function and alignment specifiers, ...).
    checkDeclarationConstraints(d, diagnostics);
    // C 6.7.6.2p1: array size must be > 0 when it is a constant expression.
    checkArraySizes(d->declarator, diagnostics);
    // External-level semantic checks: storage-class constraints
    if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Auto) || d->specifiers.hasStorage(wvmcc::parser::StorageClass::Register)) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        if (d->specifiers.hasStorage(wvmcc::parser::StorageClass::Auto)) diag.message = "storage-class specifier 'auto' is not allowed in external declarations";
        else diag.message = "storage-class specifier 'register' is not allowed in external declarations";
        diag.span = d->declarator->span;
        diagnostics.push_back(std::move(diag));
    }

    // 6.7.9p4: every expression in the initializer of an object with static or
    // thread storage duration shall be a constant expression or string literal.
    // checkDeclaration only sees file-scope declarations, where every object has
    // static storage duration regardless of the `static` keyword — so the rule
    // applies to any initialized object that is not a typedef or function.
    if (d->initializer.has_value()
        && !d->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)
        && !isFunctionDeclarator(d->declarator)) {
        if (!initializerIsConstant(d->initializer.value(), diagnostics)) {
            Diagnostic diag;
            diag.severity = Diagnostic::Severity::Error;
            // #270: one error, at the first non-constant element's culprit
            // (fileInitCulpritSpan), as host cc does. The comma operator
            // (6.6p3), and a failure that is not an element, keep the
            // declarator position and message.
            // typeOfExpr, which picks the culprit of a cast and the position of
            // a member, finds a file-scope name's type in declaredTypeRepr,
            // which the traversal in run() fills later; fill it with the names
            // declared before this declaration, then give it back as it was
            // (as recordFileScopeSizeofValues does).
            auto savedTypes = declaredTypeRepr;
            for (const auto &ext : tu_->externals) {
                if (!ext) continue;
                const DeclarationSpecifiers *specs = nullptr;
                DeclaratorPtr decl;
                if (auto fd = std::get_if<FunctionDefPtr>(&ext->decl)) {
                    if (!*fd) continue;
                    specs = &(*fd)->specifiers;
                    decl = (*fd)->declarator;
                } else if (auto dp = std::get_if<DeclarationPtr>(&ext->decl)) {
                    if (*dp == d) break;
                    if (!*dp || (*dp)->specifiers.hasStorage(wvmcc::parser::StorageClass::Typedef)) continue;
                    specs = &(*dp)->specifiers;
                    decl = (*dp)->declarator;
                } else {
                    continue;
                }
                if (!decl) continue;
                std::string name = declaratorName(decl);
                if (!name.empty())
                    if (auto t = canonicalTypeRepr(*specs, decl)) declaredTypeRepr[name] = t;
            }
            ExprPtr culprit;
            initializerCulprit(d->initializer.value(), culprit);
            const bool comma = culprit && culprit->kind == Expr::Kind::Binary
                && std::static_pointer_cast<BinaryExpr>(culprit)->op == ",";
            std::optional<wvmcc::SourceSpan> culpritSpan;
            if (culprit && !comma) culpritSpan = fileInitCulpritSpan(culprit);
            declaredTypeRepr = std::move(savedTypes);
            if (culpritSpan) {
                diag.message = "initializer element is not a compile-time constant";
                diag.span = culpritSpan;
            } else {
                diag.message = "initializer for object with static storage duration must be constant expression or string literal";
                diag.span = d->span;
            }
            diagnostics.push_back(std::move(diag));
        }
    }

    // #254: 6.7.3p2, nor a pointer to a function type.
    diagnoseRestrictFunctionPointer(d->specifiers, d->declarator, diagnostics);

    // #260/#266: 6.7.3p2, a `restrict` in the declaration specifiers shall
    // qualify a pointer type: the type the specifiers name, not the declared
    // object's type (`restrict int *p` is an error, `restrict IP pa[3]` with
    // `typedef int *IP;` is not). Reported at the `restrict` keyword.
    diagnoseRestrictNonPointer(d->specifiers, diagnostics);

    // 6.7.9p3: the type of an initialized object shall be a complete object
    // type (or an array of unknown size). Reject an initializer for an object
    // whose struct/union type has no definition visible at this point.
    if (d->initializer.has_value()) {
        auto objTy = canonicalTypeRepr(d->specifiers, d->declarator);
        if (!objTy) objTy = buildTypeFromDeclaration(d->specifiers, d->declarator, false, nullptr);
        if (objTy && (objTy->kind == TypeNode::Kind::Struct
                      || objTy->kind == TypeNode::Kind::Union)) {
            bool complete = objTy->su && objTy->su->hasBody;
            if (!complete && objTy->su && objTy->su->name.has_value())
                complete = structUnionTagDefs.count(*objTy->su->name) != 0;
            if (!complete) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Error;
                diag.message = "initializer for object of incomplete type";
                diag.span = d->span;
                diagnostics.push_back(std::move(diag));
            }
        }
    }

    // designator indexes must be integer constant expressions regardless of storage class
    if (d->initializer.has_value()) {
        checkDesignatorIndexes(d->initializer.value(), diagnostics);
    }

    // Struct/union specifier semantic check (C 6.7.2.1): if a struct-or-union
    // specifier has a body but contains no named members (neither directly nor
    // via anonymous nested struct/union), the behavior is undefined — report.
    for (const auto &ts : d->specifiers.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
            if (ts.su && ts.su->hasBody) {
                if (!structOrUnionHasNamedMember(ts.su)) {
                    Diagnostic diag;
                    diag.severity = Diagnostic::Severity::Error;
                    diag.message = "struct/union has no named members";
                    diag.span = d->span;
                    diagnostics.push_back(std::move(diag));
                }
            }
        } else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Atomic) {
            if (ts.atomicInner) {
                for (const auto &its : ts.atomicInner->typeSpecifiers) {
                    if (its.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
                        if (its.su && its.su->hasBody) {
                            if (!structOrUnionHasNamedMember(its.su)) {
                                Diagnostic diag;
                                diag.severity = Diagnostic::Severity::Error;
                                diag.message = "struct/union has no named members";
                                diag.span = d->span;
                                diagnostics.push_back(std::move(diag));
                            }
                        }
                    }
                }
            }
        }
    }

    // Initialization checks (C 6.7.9): basic validation for initializer forms
    if (d->initializer) {
        auto typeNode = canonicalTypeRepr(d->specifiers, d->declarator);
        unbraceStringInitializer(typeNode, d->initializer.value());   // #235
        diagnoseStringArrayInit(typeNode, d->initializer.value(), diagnostics);   // #321 (A45)
        // #183: give every brace-elided subaggregate its own braces first, so
        // the clause counts and per-member checks below, and the static-data
        // encoder after them, see one clause per member or element.
        normalizeBraceElision(typeNode, d->initializer.value(), *this);
        // #184: every `[n]` designator within its array's bounds.
        checkDesignatorIndexRanges(typeNode, d->initializer.value(),
                                   curDiagnostics ? *curDiagnostics : diagnostics, *this);
        // helper: count top-level initializer clauses
        auto countInitClauses = [](const InitializerPtr &init)->size_t {
            if (!init) return 0;
            if (init->kind == Initializer::Kind::Expr) return 1;
            return init->clauses.size();
        };
        size_t nclauses = countInitClauses(d->initializer.value());
        // Ensure we have a diagnostics sink usable both from first-pass checks
        // (when `curDiagnostics` may be null) and traversal-time checks.
        auto outDiag = curDiagnostics ? curDiagnostics : &diagnostics;

        // Perform recursive validation of the initializer against the canonical type
        // (this will also complete array sizes in some nested cases).
        validateInitializerAgainstType(typeNode, d->initializer.value(), *outDiag, d->specifiers.hasStorage(StorageClass::Static), *this, &d->span);

        // Heuristic pre-check: if the specifiers look like a simple scalar
        // type (e.g., `int`) and the declarator is not an array/function,
        // then a braced initializer-list with more than one element is
        // invalid for a scalar. This covers the common `int x = {1,2};`
        // case even if canonicalization later does not yield a Builtin node.
        // #213: a Builtin, Enum or Qualified type is already reported by
        // validateInitializerAgainstType above, so this only adds the others
        // (a pointer, `int *p = { 1, 2 }`).
        const bool scalarValidated = typeNode
            && (typeNode->kind == TypeNode::Kind::Builtin || typeNode->kind == TypeNode::Kind::Enum
                || typeNode->kind == TypeNode::Kind::Qualified);
        if (d->initializer.value()->kind == Initializer::Kind::List && nclauses > 1 && !scalarValidated) {
            bool simpleSpec = false;
            if (!d->specifiers.typeSpecifiers.empty() && d->specifiers.typeSpecifiers.front().kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) simpleSpec = true;
            if (simpleSpec && !isFunctionDeclarator(d->declarator)) {
                // ensure not an array declarator
                DeclaratorPtr c = d->declarator; bool hasArray = false;
                while (c) { if (c->kind == Declarator::Kind::Array) { hasArray = true; break; } if (c->inner.has_value()) c = c->inner.value(); else break; }
                if (!hasArray) {
                    Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                    diag.message = "too many initializers for scalar";
                    const auto &second = d->initializer.value()->clauses[1].init;   // #213: at the first value with no place
                    diag.span = second ? second->span : d->span;
                    outDiag->push_back(std::move(diag));
                }
            }
        }

        // If the declaration has an array declarator with no size, try to
        // complete it from the initializer in simple cases (string-literal
        // for char arrays or braced list with no designators).
        DeclaratorPtr arrayDeclWithoutSize = findFirstArrayDeclaratorWithoutSize(d->declarator);
        if (arrayDeclWithoutSize
            && completeDeclaredArraySize(arrayDeclWithoutSize, typeNode, d->initializer.value(), *this)) {
            // #235: an array of unknown size, completed as a compound literal is.
        } else if (arrayDeclWithoutSize) {
            // string-literal -> char[]/wide-char[] special-case: set size to
            // (element count)+1. The lexer strips the encoding prefix, so the
            // literal's `value` holds one entry per source character regardless
            // of width — element count = value.size(). A wide-char array
            // (wchar_t[]) takes a wide string literal (6.7.9p15); its element is
            // a wider integer Builtin, so accept any integer-Builtin element.
            if (d->initializer.value()->kind == Initializer::Kind::Expr && d->initializer.value()->expr && d->initializer.value()->expr->kind == Expr::Kind::String) {
                if (typeNode && typeNode->kind == TypeNode::Kind::Array && typeNode->element) {
                    bool isCharLike = false;
                    if (typeNode->element->kind == TypeNode::Kind::Builtin) {
                        using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                        for (auto st : typeNode->element->simple) {
                            if (st == S::Char || st == S::Short || st == S::Int
                                || st == S::Long || st == S::Unsigned || st == S::Signed) { isCharLike = true; break; }
                        }
                        if (!isCharLike && typeNode->element->text == "char") isCharLike = true;
                    }
                    if (isCharLike) {
                        auto sl = std::dynamic_pointer_cast<StringLiteral>(d->initializer.value()->expr);
                        if (sl) {
                            long long len = static_cast<long long>(sl->elementCount()) + 1; // include NUL (#168: elements, not bytes)
                            arrayDeclWithoutSize->array.size = makeIntegerLiteral(len);
                            if (typeNode && typeNode->kind == TypeNode::Kind::Array) typeNode->sizeExpr = arrayDeclWithoutSize->array.size.value();
                            nclauses = 1;
                        }
                    }
                }
            } else if (d->initializer.value()->kind == Initializer::Kind::List) {
                // Complete the size from the initializer (6.7.9p22): the largest
                // index reached + 1, counting both designated indices and the
                // sequential positions between/after them. A designator `[k]`
                // repositions the cursor to k; the next undesignated clause goes
                // to k+1. This sets the *declarator's* array.size, which is what
                // sizeof/_Static_assert reads — so it must handle designators,
                // not just a plain clause count.
                long long cursor = 0, maxLen = 0;
                for (const auto &cl : d->initializer.value()->clauses) {
                    if (!cl.designators.empty()
                        && cl.designators.front().kind == Designator::Kind::Index
                        && cl.designators.front().index) {
                        auto vi = ConstExprEvaluator::evalIntegerConstantExpr(cl.designators.front().index.value());
                        if (vi.has_value()) cursor = *vi;
                    }
                    cursor += 1;
                    if (cursor > maxLen) maxLen = cursor;
                }
                arrayDeclWithoutSize->array.size = makeIntegerLiteral(maxLen);
                if (typeNode && typeNode->kind == TypeNode::Kind::Array) typeNode->sizeExpr = arrayDeclWithoutSize->array.size.value();
            }
        }

        if (typeNode) {
            if (typeNode->kind == TypeNode::Kind::Builtin) {
                // scalar: more than one initializer is reported by
                // validateInitializerAgainstType above (#213: once).
            } else if (typeNode->kind == TypeNode::Kind::Struct || typeNode->kind == TypeNode::Kind::Union) {
                // count members: every named declarator (a single
                // struct-declaration may declare several, `int a, b;` is two),
                // and each anonymous struct/union member as one (#197)
                const auto slots = initMemberSlots(typeNode, *this);
                size_t members = slots.size();
                // #225: follow the position of each clause, not their count: a
                // designator moves to the member it names and every clause then
                // moves on by one (6.7.9p17), so several clauses may initialize
                // one member (`.s.q = 3, .s.p = 2` is two clauses for `s`). An
                // undesignated value past the last member is excess (6.7.9p2).
                // A designator this cannot place (a chain, a member of an
                // anonymous member, an unknown member, `[n]`) leaves the
                // position unknown and the check stops there.
                // #213: a union's excess value is reported by
                // validateInitializerAgainstType (any value after the first
                // clause, 6.7.9p17), which covers every case this would report;
                // checking unions here too reported `{ .in.x = 1, 2, 3 }` twice.
                if (d->initializer.value()->kind == Initializer::Kind::List && members > 0
                    && typeNode->kind == TypeNode::Kind::Struct) {
                    size_t pos = 0;
                    for (const auto &cl : d->initializer.value()->clauses) {
                        if (!cl.designators.empty()) {
                            const auto &des = cl.designators.front();
                            size_t k = members;
                            if (cl.designators.size() == 1 && des.kind == Designator::Kind::Member) {
                                for (size_t j = 0; j < members; ++j)
                                    if (des.member == (slots[j].first.empty()
                                                           ? anonymousMemberDesignatorName(j)
                                                           : slots[j].first)) { k = j; break; }
                            }
                            if (k == members) break;
                            pos = k + 1;
                            continue;
                        }
                        if (pos >= members) {
                            Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                            diag.message = "excess elements in initializer";
                            diag.span = cl.init ? cl.init->span : d->span;   // #213: at the excess value
                            outDiag->push_back(std::move(diag));
                            break;
                        }
                        ++pos;
                    }
                }
                // An unknown member in a designator is reported by
                // checkDesignatorIndexRanges (#209).
            } else if (typeNode->kind == TypeNode::Kind::Array) {
                // If array size known and initializer is list, check for excess elements
                if (typeNode->sizeExpr.has_value()) {
                    auto v = ConstExprEvaluator::evalIntegerConstantExpr(typeNode->sizeExpr.value());
                    if (v.has_value() && *v >= 0 && d->initializer.value()->kind == Initializer::Kind::List) {
                        // #225: by position, as for a struct above: `[k]` moves to
                        // element k, every clause then moves on by one, and an
                        // undesignated value past the last element is excess
                        // (6.7.9p2, p17), e.g. `{ [1] = 1, 2 }` for `int[2]`.
                        // A designator this cannot place leaves the position
                        // unknown and the check stops there.
                        const size_t len = static_cast<size_t>(*v);
                        size_t pos = 0;
                        for (const auto &cl : d->initializer.value()->clauses) {
                            if (!cl.designators.empty()) {
                                const auto &des = cl.designators.front();
                                if (cl.designators.size() != 1 || des.kind != Designator::Kind::Index
                                    || !des.index) break;
                                auto idx = ConstExprEvaluator::evalIntegerConstantExpr(des.index.value());
                                if (!idx || *idx < 0) break;
                                pos = static_cast<size_t>(*idx) + 1;
                                continue;
                            }
                            if (pos >= len) {
                                Diagnostic diag; diag.severity = Diagnostic::Severity::Error;
                                diag.message = "excess elements in initializer";
                                diag.span = cl.init ? cl.init->span : d->span;   // #213: at the excess value
                                outDiag->push_back(std::move(diag));
                                break;
                            }
                            ++pos;
                        }
                    }
                }
                // special-case: char array initialized with string literal handled above
            }
        }
    }

    // track internal (static) definitions for duplicate checking
    if (!d->declarator->id.name.empty() && d->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)) {
        std::string nm = d->declarator->id.name;
        bool definitive = d->initializer.has_value();
        auto it = internalDefs.find(nm);
        if (definitive) {
            if (it != internalDefs.end() && it->second.second) {
                // duplicate internal definition handled by parser (constraint checks). Do not emit here.
            }
            internalDefs[nm] = std::make_pair(d->span, true);
        } else {
            if (it == internalDefs.end()) internalDefs[nm] = std::make_pair(d->span, false);
        }
    }

    // Restrict qualifier association check (C 6.7.3.1, conservative):
    // If a restrict-qualified pointer is initialized from the address of an
    // object (e.g., `T * restrict p = &obj;`), record association. If later a
    // non-restrict pointer is initialized to the address of the same object,
    // emit a diagnostic because that may violate the restrict association.
    auto declaratorIsPointer = [](const DeclaratorPtr &dd)->bool {
        DeclaratorPtr cur = dd;
        while (cur) {
            if (cur->kind == Declarator::Kind::Pointer) return true;
            if (cur->inner.has_value()) cur = cur->inner.value(); else break;
        }
        return false;
    };

    bool hasRestrict = false;
    // top-level qualifiers
    if (d->specifiers.hasTypeQual(TypeQualifier::Restrict)) hasRestrict = true;
    // pointer-level qualifiers: check any pointer node
    DeclaratorPtr curd = d->declarator;
    while (curd) {
        if (curd->kind == Declarator::Kind::Pointer) {
            if (hasTypeQual(curd->ptrQual, TypeQualifier::Restrict)) hasRestrict = true;
        }
        if (curd->inner.has_value()) curd = curd->inner.value(); else break;
    }

    if (d->initializer && declaratorIsPointer(d->declarator)) {
        // check initializer is address-of an identifier: unary '&' with IdentifierExpr
        if (d->initializer.value()->kind == Initializer::Kind::Expr && d->initializer.value()->expr) {
            auto ie = d->initializer.value()->expr;
            if (ie->kind == Expr::Kind::Unary) {
                auto ue = std::dynamic_pointer_cast<UnaryExpr>(ie);
                if (ue && ue->op == "&" && ue->rhs && ue->rhs->kind == Expr::Kind::Ident) {
                    auto id = std::dynamic_pointer_cast<IdentifierExpr>(ue->rhs);
                    if (id && !id->name.empty()) {
                        const std::string obj = id->name;
                        // if this declaration has restrict, record association
                        if (hasRestrict) {
                            // record first seen restrict association for this object
                            if (restrictAssoc.find(obj) == restrictAssoc.end()) {
                                restrictAssoc[obj] = std::make_pair(declaratorName(d->declarator), d->span);
                            }
                        } else {
                            // non-restrict pointer initialized to &obj; if we have prior restrict association, emit diagnostic
                            auto it = restrictAssoc.find(obj);
                            if (it != restrictAssoc.end()) {
                                Diagnostic diag;
                                diag.severity = Diagnostic::Severity::Error;
                                diag.message = "non-restrict pointer '" + declaratorName(d->declarator) + "' may alias object '" + obj + "' associated with restrict pointer '" + it->second.first + "'";
                                diag.span = d->span;
                                diagnostics.push_back(std::move(diag));
                            }
                        }
                    }
                }
            }
        }
    }
}

void Semantic::onStaticAssert(const ExternalDecl::StaticAssertPtr &sa) {
    (void)sa;
    if (!sa) return;
    if (!curDiagnostics) return;
    // Evaluate the controlling constant-expression. #81: install a type resolver
    // (backed by typeOfExpr) so `sizeof`/`_Alignof` of a declared object,
    // member, or array element resolves — the standalone evaluator has no symbol
    // table, so these forms are deferred here from the parser.
    ConstExprEvaluator::ResolverScope resolver(
        [this](const ExprPtr &e) -> TypeNodePtr { return typeOfExpr(e).type; },
        // #81: `_Alignof(obj)` reports the object's declared alignment, which
        // _Alignas may raise above the type's natural alignment. File-scope
        // objects record their computed _Alignas value in `seenAlign`; a hit
        // with a value overrides, otherwise (nullopt) the type alignment is used.
        [this](const ExprPtr &e) -> std::optional<long long> {
            if (!e || e->kind != Expr::Kind::Ident) return std::nullopt;
            auto id = std::dynamic_pointer_cast<IdentifierExpr>(e);
            if (!id) return std::nullopt;
            auto it = seenAlign.find(id->name);
            if (it != seenAlign.end() && it->second.value.has_value())
                return it->second.value;
            return std::nullopt;
        });
    auto val = ConstExprEvaluator::evalIntegerConstantExpr(sa->expr);
    if (!val.has_value()) {
        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "_Static_assert requires an integer constant expression";
        if (sa->expr) d.span = sa->expr->span;
        curDiagnostics->push_back(std::move(d));
        return;
    }
    // If value != 0, declaration has no effect; if value == 0, emit diagnostic with string literal text
    if (*val == 0) {
        std::string msgText = "static assertion failed";
        if (sa->message && sa->message->kind == Expr::Kind::String) {
            auto sl = std::dynamic_pointer_cast<StringLiteral>(sa->message);
            if (sl) msgText = sl->value;
        }
        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = msgText;
        if (sa->expr) d.span = sa->expr->parenSpan.value_or(sa->expr->span);   // #219: at its `(`, as host cc
        curDiagnostics->push_back(std::move(d));
    }
}

// --- Type-classification helpers for expression constraint checks ----------
// These intentionally treat an *unknown* type (null) as "not classifiable" so
// callers stay conservative and never reject an expression whose type we could
// not determine.
namespace {
bool tcIsVoid(const std::shared_ptr<TypeNode> &t) {
    if (!t || t->kind != TypeNode::Kind::Builtin) return false;
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    if (t->simple.size() == 1 && t->simple[0] == S::Void) return true;
    if (t->simple.empty() && t->text == "void") return true;
    return false;
}
bool tcIsArithmetic(const std::shared_ptr<TypeNode> &t) {
    if (!t) return false;
    if (t->kind == TypeNode::Kind::Enum) return true;
    if (t->kind != TypeNode::Kind::Builtin) return false;
    if (tcIsVoid(t)) return false;
    // A typedef-name we couldn't resolve (text set, simple empty) is unknown:
    // be conservative and do not classify it as arithmetic so we never reject.
    if (t->simple.empty() && !t->text.empty() && t->text != "void") return false;
    return true;
}
bool tcIsPointer(const std::shared_ptr<TypeNode> &t) {
    return t && t->kind == TypeNode::Kind::Pointer;
}
bool tcIsStructOrUnion(const std::shared_ptr<TypeNode> &t) {
    return t && (t->kind == TypeNode::Kind::Struct || t->kind == TypeNode::Kind::Union);
}
bool tcIsArray(const std::shared_ptr<TypeNode> &t) {
    return t && t->kind == TypeNode::Kind::Array;
}
bool tcIsFunction(const std::shared_ptr<TypeNode> &t) {
    return t && t->kind == TypeNode::Kind::Function;
}
// Scalar = arithmetic or pointer (C 6.2.5p21).
bool tcIsScalar(const std::shared_ptr<TypeNode> &t) {
    return tcIsArithmetic(t) || tcIsPointer(t);
}
// #240: a scalar type known positively (a pointer, an enumeration, or a builtin
// spelled with type specifiers), as the call-argument check classifies it; an
// empty or unresolved TypeNode is not, so well-formed code is never rejected.
bool tcIsKnownScalar(const std::shared_ptr<TypeNode> &t) {
    return tcIsPointer(t)
        || (tcIsArithmetic(t) && (t->kind == TypeNode::Kind::Enum || !t->simple.empty()));
}
// A stable code identifying an arithmetic *builtin* up to type compatibility
// (signedness and rank distinguished; redundant `signed`/`int` spelling
// collapsed so `int` and `signed int` share a code). Returns -1 for anything
// not a classifiable arithmetic builtin, so callers reject only clear
// mismatches and never well-formed code.
int tcArithKind(const std::shared_ptr<TypeNode> &t) {
    if (!t || t->kind != TypeNode::Kind::Builtin) return -1;
    if (t->simple.empty()) return -1;
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    bool isUnsigned=false, isSigned=false, isFloat=false, isDouble=false,
         isBool=false, isChar=false, isVoid=false;
    int shortCount=0, longCount=0;
    for (auto s : t->simple) {
        switch (s) {
            case S::Unsigned: isUnsigned=true; break;
            case S::Signed:   isSigned=true; break;
            case S::Float:    isFloat=true; break;
            case S::Double:   isDouble=true; break;
            case S::Bool:     isBool=true; break;
            case S::Char:     isChar=true; break;
            case S::Short:    shortCount++; break;
            case S::Long:     longCount++; break;
            default: break; // Int, etc.
        }
    }
    if (isVoid) return -1;
    if (isBool)   return 1;
    if (isDouble) return 2;          // long double aliases double in wvmcc
    if (isFloat)  return 3;
    if (isChar)   return isUnsigned ? 4 : (isSigned ? 5 : 6); // plain char is its own type
    int rank;
    if (shortCount > 0)      rank = 1;
    else if (longCount >= 2) rank = 4;
    else if (longCount == 1) rank = 3;
    else                     rank = 2; // plain int
    return 10 + rank * 2 + (isUnsigned ? 1 : 0);
}
// True when two pointer types point to *positively* incompatible types — used
// to diagnose ill-formed pointer subtraction / comparison / assignment without
// false positives. Conservative: a `void*` side, an unknown pointee, or any
// non-arithmetic/non-aggregate pointee yields false. Arithmetic pointees are
// incompatible when their tcArithKind differs (int* vs double*); struct/union
// pointees are incompatible when their tags differ.
bool tcPointeesIncompatible(const std::shared_ptr<TypeNode> &a,
                            const std::shared_ptr<TypeNode> &b) {
    if (!tcIsPointer(a) || !tcIsPointer(b)) return false;
    auto pa = a->pointee, pb = b->pointee;
    if (!pa || !pb) return false;
    if (tcIsVoid(pa) || tcIsVoid(pb)) return false;
    int ka = tcArithKind(pa), kb = tcArithKind(pb);
    if (ka >= 0 && kb >= 0) return ka != kb;
    if (tcIsStructOrUnion(pa) && tcIsStructOrUnion(pb))
        return !Semantic::typeNodesEqual(pa, pb);
    return false;
}
// #317: a type known positively not to be an integer type: floating, pointer,
// struct/union or array. An unknown type is not, so valid code is never
// rejected.
bool tcIsKnownNonInteger(std::shared_ptr<TypeNode> t) {
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    const int k = tcArithKind(t);
    return k == 2 || k == 3 || tcIsPointer(t) || tcIsStructOrUnion(t) || tcIsArray(t);
}
// #320: a floating type known positively (float, double, long double).
bool tcIsKnownFloating(std::shared_ptr<TypeNode> t) {
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    const int k = tcArithKind(t);
    return k == 2 || k == 3;
}
// #320: an incomplete object type known positively: void, or a named
// struct/union with no definition in this translation unit (`defs`). A tag
// completed anywhere in the unit counts as complete, so valid code is never
// rejected.
bool tcIsKnownIncomplete(std::shared_ptr<TypeNode> t,
                         const std::unordered_map<std::string, wvmcc::SourceSpan> &defs) {
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    if (tcIsVoid(t)) return true;
    return tcIsStructOrUnion(t) && t->su && t->su->name.has_value()
        && !t->su->hasBody && defs.count(*t->su->name) == 0;
}
// #320: `struct U` / `union U`, for a diagnostic about the incomplete type `t`.
std::string tcTagName(std::shared_ptr<TypeNode> t) {
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    if (!t || !t->su || !t->su->name.has_value()) return "void";
    return (t->kind == TypeNode::Kind::Union ? "union " : "struct ") + *t->su->name;
}
// #324: a type's spelling for a diagnostic, for the forms an incomplete array
// type's element can take; anything else falls back to its textual form.
std::string tcSpellType(std::shared_ptr<TypeNode> t) {
    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
    if (!t) return "?";
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    switch (t->kind) {
        case TypeNode::Kind::Array: return tcSpellType(t->element) + "[]";
        case TypeNode::Kind::Pointer: return tcSpellType(t->pointee) + " *";
        case TypeNode::Kind::Struct: case TypeNode::Kind::Union: return tcTagName(t);
        case TypeNode::Kind::Enum:
            return t->su && t->su->name.has_value() ? "enum " + *t->su->name : "enum";
        case TypeNode::Kind::Builtin: {
            if (t->simple.empty()) return t->text.empty() ? "?" : t->text;
            std::string out;
            for (auto s : t->simple) {
                const char *w = nullptr;
                switch (s) {
                    case S::Void: w = "void"; break;      case S::Char: w = "char"; break;
                    case S::Short: w = "short"; break;    case S::Int: w = "int"; break;
                    case S::Long: w = "long"; break;      case S::Float: w = "float"; break;
                    case S::Double: w = "double"; break;  case S::Signed: w = "signed"; break;
                    case S::Unsigned: w = "unsigned"; break; case S::Bool: w = "_Bool"; break;
                    case S::Complex: w = "_Complex"; break;  case S::Imaginary: w = "_Imaginary"; break;
                    default: break;
                }
                if (!w) continue;
                if (!out.empty()) out += ' ';
                out += w;
            }
            return out.empty() ? "?" : out;
        }
        default: return "?";
    }
}
} // namespace

// #239: decided by the expression's kind only, not by ExprTypeResult::isLvalue,
// which not every lvalue path sets. A parenthesized expression is its inner
// expression here, so `(3)++` is covered. An identifier is an rvalue only when
// it names an enumeration constant that no local object hides.
bool Semantic::isDefinitelyRvalue(const ExprPtr &e) const {
    if (!e) return false;
    switch (e->kind) {
        case Expr::Kind::Integer: case Expr::Kind::Float: case Expr::Kind::Char:
        case Expr::Kind::Binary: case Expr::Kind::Ternary: case Expr::Kind::Call:
        case Expr::Kind::Cast: case Expr::Kind::PostfixUnary:
        case Expr::Kind::Sizeof: case Expr::Kind::AlignOf:
            return true;
        case Expr::Kind::Unary: {
            auto ue = std::dynamic_pointer_cast<UnaryExpr>(e);
            return ue && ue->op != "*";
        }
        case Expr::Kind::Ident: {
            auto id = std::dynamic_pointer_cast<IdentifierExpr>(e);
            return id && enumeratorNames_.count(id->name) && !lookupLocal(id->name);
        }
        default:
            return false;
    }
}

bool Semantic::readsObjectValue(const ExprPtr &e) const {
    if (!e) return false;
    switch (e->kind) {
        case Expr::Kind::Ident:
            // An object is an lvalue; an enumeration constant and a function
            // designator are not.
            return typeOfExpr(e).isLvalue;
        case Expr::Kind::Call: case Expr::Kind::Member: case Expr::Kind::Index:
        case Expr::Kind::PostfixUnary: case Expr::Kind::CompoundLiteral:
            return true;
        case Expr::Kind::Unary: {
            auto ue = std::static_pointer_cast<UnaryExpr>(e);
            if (ue->op == "*" || ue->op == "&" || ue->op == "++" || ue->op == "--") return true;
            return readsObjectValue(ue->rhs);
        }
        case Expr::Kind::Binary: {
            auto be = std::static_pointer_cast<BinaryExpr>(e);
            const std::string &op = be->op;
            if (op == "," || (op.size() >= 1 && op.back() == '=' && op != "==" && op != "!="
                              && op != "<=" && op != ">="))
                return true;
            return readsObjectValue(be->lhs) || readsObjectValue(be->rhs);
        }
        case Expr::Kind::Ternary: {
            auto te = std::static_pointer_cast<TernaryExpr>(e);
            return readsObjectValue(te->cond) || readsObjectValue(te->thenExpr)
                || readsObjectValue(te->elseExpr);
        }
        case Expr::Kind::Cast:
            return readsObjectValue(std::static_pointer_cast<CastExpr>(e)->expr);
        default:
            return false;
    }
}

std::optional<long long> Semantic::evalIceInScope(const ExprPtr &e) const {
    ConstExprEvaluator::ValueResolverScope enumValues(
        [this](const ExprPtr &x) -> std::optional<long long> {
            if (!x || x->kind != Expr::Kind::Ident) return std::nullopt;
            const auto &n = std::static_pointer_cast<IdentifierExpr>(x)->name;
            if (!enumeratorNames_.count(n) || lookupLocal(n)) return std::nullopt;
            auto it = fileScopeEnumValues_.find(n);
            if (it == fileScopeEnumValues_.end()) return std::nullopt;
            return it->second;
        });
    return ConstExprEvaluator::evalIntegerConstantExpr(e);
}

void Semantic::diagnoseStaticScalarInit(const DeclarationPtr &d, const std::shared_ptr<TypeNode> &t) {
    if (!curDiagnostics || !d || !d->declarator || !d->initializer.has_value() || !tcIsKnownScalar(t))
        return;
    const ExprPtr value = d->initializer.value()->expr;
    if (!value) return;
    // typeOfExpr reports only into curDiagnostics; the initializer is visited
    // (and reports) on its own.
    auto *out = curDiagnostics;
    curDiagnostics = nullptr;
    const auto initRes = typeOfExpr(value);
    curDiagnostics = out;
    if (tcIsStructOrUnion(initRes.type) || tcIsVoid(initRes.type)) return;
    const std::string why = assignMismatch(t, initRes, value);
    if (why.empty()) return;
    Diagnostic diag;
    diag.severity = Diagnostic::Severity::Error;
    diag.message = "initialization " + why;
    DeclaratorPtr id = d->declarator;
    while (id && id->kind != Declarator::Kind::Identifier && id->inner.has_value())
        id = id->inner.value();
    diag.span = (id && id->kind == Declarator::Kind::Identifier && id->nameSpan)
        ? *id->nameSpan : d->declarator->span;
    curDiagnostics->push_back(std::move(diag));
}

// #320: 6.5.16.1p1, which also governs initialization (6.7.9p11), arguments
// to a prototyped function (6.5.2.2p2) and return (6.8.6.4p3). Only a pair of
// types known positively is judged; anything unknown is accepted. Qualifiers
// of a pointed-to type are not represented in TypeNode, so the
// discarded-qualifier rule is not checked here.
std::string Semantic::assignMismatch(const std::shared_ptr<TypeNode> &left, const ExprTypeResult &r,
                                     const ExprPtr &rexpr) const {
    auto unqual = [](std::shared_ptr<TypeNode> t) {
        while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
        return t;
    };
    auto L = unqual(left);
    auto R = unqual(r.type);
    if (!L || !R) return {};
    // An array or a function designator converts to a pointer (6.3.2.1p3-4).
    if (R->kind == TypeNode::Kind::Array || R->kind == TypeNode::Kind::Function || r.isFunctionDesignator) {
        auto p = std::make_shared<TypeNode>();
        p->kind = TypeNode::Kind::Pointer;
        p->pointee = R->kind == TypeNode::Kind::Array ? R->element : R;
        R = p;
    }
    auto knownArith = [](const std::shared_ptr<TypeNode> &t) {
        return tcIsKnownScalar(t) && !tcIsPointer(t);
    };
    auto isBool = [](const std::shared_ptr<TypeNode> &t) {
        return t->kind == TypeNode::Kind::Builtin && tcArithKind(t) == 1;
    };
    // A null pointer constant (6.3.2.3p3): an integer constant expression
    // with the value 0, or one cast to void *.
    auto mayBeNullConstant = [&](ExprPtr x) {
        if (x && x->kind == Expr::Kind::Cast) {
            auto cx = std::dynamic_pointer_cast<CastExpr>(x);
            auto ct = cx ? unqual(cx->type) : nullptr;
            if (!tcIsPointer(ct) || !tcIsVoid(unqual(ct->pointee))) return false;
            x = cx->expr;
        }
        if (!x) return true;
        // #320 A17: an enumeration constant has its value (#322's resolver).
        auto v = evalIceInScope(x);
        return v.has_value() && *v == 0;
    };
    if (knownArith(L)) {
        if (tcIsPointer(R) && !isBool(L)) return "makes integer from pointer without a cast";
        if (tcIsStructOrUnion(R)) return "from incompatible type";
        return {};
    }
    if (tcIsPointer(L)) {
        if (knownArith(R)) {
            if (tcIsKnownFloating(R)) return "from incompatible type";
            return mayBeNullConstant(rexpr) ? std::string() : "makes pointer from integer without a cast";
        }
        if (tcIsStructOrUnion(R)) return "from incompatible type";
        if (!tcIsPointer(R)) return {};
        auto pl = unqual(L->pointee), pr = unqual(R->pointee);
        if (!pl || !pr) return {};
        const bool fl = tcIsFunction(pl), fr = tcIsFunction(pr);
        if (fl && fr) {
            // Function types are compatible when their return types and
            // their parameter lists are (6.7.6.3p15); a mismatch is reported
            // only between types known positively.
            auto differ = [&](const std::shared_ptr<TypeNode> &a0, const std::shared_ptr<TypeNode> &b0) {
                auto a = unqual(a0), b = unqual(b0);
                if (!a || !b) return false;
                if (knownArith(a) && knownArith(b)) return tcArithKind(a) != tcArithKind(b);
                return (knownArith(a) && (tcIsPointer(b) || tcIsVoid(b)))
                    || (knownArith(b) && (tcIsPointer(a) || tcIsVoid(a)));
            };
            if (differ(pl->element, pr->element)) return "from incompatible pointer type";
            if (pl->hasParamTypeList && pr->hasParamTypeList) {
                if (pl->isVariadic != pr->isVariadic || pl->params.size() != pr->params.size())
                    return "from incompatible pointer type";
                for (size_t i = 0; i < pl->params.size(); ++i)
                    if (differ(pl->params[i], pr->params[i])) return "from incompatible pointer type";
            }
            return {};
        }
        // A pointer to a function and a pointer to an object type do not
        // convert to each other; void * converts to a function pointer only
        // as a null pointer constant.
        if (fl && !fr) {
            if (tcIsVoid(pr) && mayBeNullConstant(rexpr)) return {};
            if (tcIsVoid(pr) || knownArith(pr) || tcIsPointer(pr) || tcIsStructOrUnion(pr))
                return "from incompatible pointer type";
            return {};
        }
        if (fr && !fl) {
            // #320: nor to void *, which converts only to and from pointers
            // to object types (6.3.2.3p1).
            if (tcIsVoid(pl) || knownArith(pl) || tcIsPointer(pl) || tcIsStructOrUnion(pl))
                return "from incompatible pointer type";
            return {};
        }
        if (tcPointeesIncompatible(L, R)) return "from incompatible pointer type";
        // The left pointee has all the qualifiers of the right one
        // (6.5.16.1p1). Compared only on a base type the qualifiers are
        // recorded for: not a pointer, array, _Atomic or unresolved
        // typedef-name pointee.
        auto qualKnown = [](const std::shared_ptr<TypeNode> &t) {
            return t && (t->kind == TypeNode::Kind::Struct || t->kind == TypeNode::Kind::Union
                         || t->kind == TypeNode::Kind::Enum
                         || (t->kind == TypeNode::Kind::Builtin && !t->simple.empty()));
        };
        // A base type's const and volatile; restrict qualifies only a pointer
        // (6.7.3p2), and on a base type it is reported on its own.
        auto baseCv = [](TypeQualifier q) {
            TypeQualifier r = TypeQualifier::None;
            if (hasTypeQual(q, TypeQualifier::Const)) r |= TypeQualifier::Const;
            if (hasTypeQual(q, TypeQualifier::Volatile)) r |= TypeQualifier::Volatile;
            return r;
        };
        // #320: a pointee that is itself a pointer. Its own qualifiers obey
        // the rule above; the types below it must be compatible, which takes
        // the same qualifiers at every level (6.7.3p10, 6.7.6.1p2):
        // `int **` does not convert to `const int **`.
        if (tcIsPointer(L->pointee) && tcIsPointer(R->pointee)) {
            for (auto [q, name] : {std::pair{TypeQualifier::Const, "const"},
                                   std::pair{TypeQualifier::Volatile, "volatile"},
                                   std::pair{TypeQualifier::Restrict, "restrict"}})
                if (hasTypeQual(R->pointee->ptrQual, q) && !hasTypeQual(L->pointee->ptrQual, q))
                    return std::string("discards '") + name + "' qualifier from pointer target type";
            for (auto a = L->pointee->pointee, b = R->pointee->pointee; a && b;) {
                if (tcIsPointer(a) && tcIsPointer(b)) {
                    if (a->ptrQual != b->ptrQual) return "from incompatible pointer type";
                    a = a->pointee;
                    b = b->pointee;
                    continue;
                }
                if (qualKnown(a) && qualKnown(b) && baseCv(a->qual) != baseCv(b->qual))
                    return "from incompatible pointer type";
                break;
            }
            return {};
        }
        // #320: a pointee that is an array. Its qualifiers are its element's
        // (6.7.3p9); one the right element has and the left lacks is dropped,
        // and the array types are then incompatible. A qualifier added is
        // accepted, as C23 allows.
        if (L->pointee->kind == TypeNode::Kind::Array && R->pointee->kind == TypeNode::Kind::Array) {
            auto a = L->pointee, b = R->pointee;
            while (a && b && a->kind == TypeNode::Kind::Array && b->kind == TypeNode::Kind::Array) {
                a = a->element;
                b = b->element;
            }
            auto dropped = [](TypeQualifier left, TypeQualifier right) {
                for (auto q : {TypeQualifier::Const, TypeQualifier::Volatile})
                    if (hasTypeQual(right, q) && !hasTypeQual(left, q)) return true;
                return false;
            };
            if (a && b && tcIsPointer(a) && tcIsPointer(b)) {
                if (dropped(a->ptrQual, b->ptrQual)) return "from incompatible pointer type";
            } else if (qualKnown(a) && qualKnown(b) && dropped(a->qual, b->qual)) {
                return "from incompatible pointer type";
            }
            return {};
        }
        if (qualKnown(L->pointee) && qualKnown(R->pointee)) {
            for (auto [q, name] : {std::pair{TypeQualifier::Const, "const"},
                                   std::pair{TypeQualifier::Volatile, "volatile"}})
                if (hasTypeQual(R->pointee->qual, q) && !hasTypeQual(L->pointee->qual, q))
                    return std::string("discards '") + name + "' qualifier from pointer target type";
        }
        return {};
    }
    if (tcIsStructOrUnion(L)) {
        if (knownArith(R) || tcIsPointer(R)) return "from incompatible type";
        if (tcIsStructOrUnion(R) && L->su && R->su && L->su->name.has_value() && R->su->name.has_value()
            && (L->kind != R->kind || *L->su->name != *R->su->name))
            return "from incompatible type";
    }
    return {};
}

Semantic::ExprTypeResult Semantic::typeOfExpr(const ExprPtr &e) const {
    ExprTypeResult res;
    if (!e) return res;
    switch (e->kind) {
        case Expr::Kind::Ident: {
            auto id = std::dynamic_pointer_cast<IdentifierExpr>(e);
            if (!id) break;
            // Block-scope (local) objects take precedence over file-scope names.
            if (const LocalSym *ls = lookupLocal(id->name)) {
                if (ls->type) {
                    res.type = ls->type;
                    if (res.type->kind == TypeNode::Kind::Function) {
                        res.isFunctionDesignator = true;
                    } else {
                        res.isLvalue = true;
                        res.isConst = ls->isConst;
                        res.isRegister = ls->isRegister;
                    }
                }
                break;
            }
            // #320 A17: an enumeration constant the parser left as a name has
            // type int (6.4.4.3p2) and is not an lvalue.
            if (enumeratorNames_.count(id->name) && !declaredTypeRepr.count(id->name)) {
                auto tn = std::make_shared<TypeNode>();
                tn->kind = TypeNode::Kind::Builtin;
                tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                res.type = tn;
                break;
            }
            // Look up declared type representation for the identifier (file scope)
            auto it = declaredTypeRepr.find(id->name);
            if (it != declaredTypeRepr.end() && it->second) {
                res.type = it->second;
                if (res.type->kind == TypeNode::Kind::Function) {
                    res.isFunctionDesignator = true;
                } else {
                    // If it's not a function, the identifier designates an object and is an lvalue
                    res.isLvalue = true;
                }
                break;
            }
            // #274: a block-scope extern object whose name has no file-scope
            // declaration yet.
            for (auto sc = blockExternTypes_.rbegin(); sc != blockExternTypes_.rend(); ++sc) {
                auto bx = sc->find(id->name);
                if (bx == sc->end() || !bx->second) continue;
                res.type = bx->second;
                if (res.type->kind == TypeNode::Kind::Function) res.isFunctionDesignator = true;
                else res.isLvalue = true;
                break;
            }
            break;
        }
        case Expr::Kind::Integer: {
            // integer literal -> int type
            auto tn = std::make_shared<TypeNode>();
            tn->kind = TypeNode::Kind::Builtin;
            tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Int);
            res.type = tn;
            break;
        }
        case Expr::Kind::Float: {
            auto tn = std::make_shared<TypeNode>();
            tn->kind = TypeNode::Kind::Builtin;
            tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Double);
            res.type = tn;
            break;
        }
        case Expr::Kind::Char: {
            auto tn = std::make_shared<TypeNode>();
            tn->kind = TypeNode::Kind::Builtin;
            // #168: L'x' is wchar_t, u'x' char16_t, U'x' char32_t (6.4.4.4p11).
            auto cl = std::dynamic_pointer_cast<CharLiteral>(e);
            if (cl && cl->prefix) tn->simple = literalElementSpecs(cl->prefix);
            else tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Char);
            res.type = tn;
            break;
        }
        case Expr::Kind::String: {
            // string literal is an lvalue of array of char
            auto sl = std::dynamic_pointer_cast<StringLiteral>(e);
            auto elem = std::make_shared<TypeNode>();
            elem->kind = TypeNode::Kind::Builtin;
            elem->simple = literalElementSpecs(sl ? sl->prefix : 0);   // #168

            auto arr = std::make_shared<TypeNode>();
            arr->kind = TypeNode::Kind::Array;
            arr->element = elem;
            // sizeExpr left null (unknown/implicit) and array is an lvalue
            res.type = arr;
            res.isLvalue = true;
            break;
        }
        case Expr::Kind::GenericSelection: {
            auto g = std::dynamic_pointer_cast<GenericSelectionExpr>(e);
            if (!g) break;
            // #263: an association type-name with a parenthesized abstract
            // declarator (`int (*)(int)`, `int (*)[2]`) names the type a
            // declaration with that declarator would have; the parser's type
            // folds it into one pointer. Built from the type-name as written,
            // so doing it again changes nothing. A type-name with `*`s before
            // the parenthesis (`int *(*)(int)`) keeps the parser's type.
            for (auto &assoc : g->assocs) {
                // #295: 6.5.1.1p2 through a VM typedef-name (the parser
                // reports a variable bound the type name spells itself).
                if (curDiagnostics && !assoc.isDefault && assoc.type && assoc.typeSpan
                    && !ConstExprEvaluator::isVmType(assoc.type)
                    && ConstExprEvaluator::isVmType(resolveTypeNameTypedefs(assoc.type))) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "'_Generic' association has a variably modified type (C17 6.5.1.1p2)";
                    d.span = *assoc.typeSpan;
                    curDiagnostics->push_back(std::move(d));
                    assoc.typeSpan.reset();   // once, though typeOfExpr may run again
                }
                if (assoc.isDefault || !assoc.typeName || !assoc.typeName->absDecl
                    || !assoc.typeName->leadingPointers.empty())
                    continue;
                if (auto full = canonicalTypeRepr(assoc.typeName->specs, assoc.typeName->absDecl))
                    assoc.type = full;
            }
            // #320: a typedef-name in an association names the type it denotes,
            // with the qualifiers written beside it (`IP const` is `int *const`),
            // so selection (here, in codegen and in ConstExprEval) compares types.
            {
                std::function<std::shared_ptr<TypeNode>(const std::shared_ptr<TypeNode> &)> resolve;
                resolve = [&](const std::shared_ptr<TypeNode> &t) -> std::shared_ptr<TypeNode> {
                    if (!t) return t;
                    if (t->kind == TypeNode::Kind::Builtin && t->simple.empty() && !t->text.empty()) {
                        auto r = resolveTypeNameTypedefs(t);
                        if (r == t || !r) return t;
                        if (t->qual == TypeQualifier::None) return r;
                        auto c = std::make_shared<TypeNode>(*r);
                        if (c->kind == TypeNode::Kind::Pointer) c->ptrQual |= t->qual;
                        else c->qual |= t->qual;
                        return c;
                    }
                    if ((t->kind == TypeNode::Kind::Pointer && t->pointee)
                        || (t->kind == TypeNode::Kind::Array && t->element)) {
                        auto &inner = t->kind == TypeNode::Kind::Pointer ? t->pointee : t->element;
                        auto r = resolve(inner);
                        if (r == inner) return t;
                        auto c = std::make_shared<TypeNode>(*t);
                        (c->kind == TypeNode::Kind::Pointer ? c->pointee : c->element) = r;
                        return c;
                    }
                    return t;
                };
                for (auto &assoc : g->assocs)
                    if (!assoc.isDefault && assoc.type) assoc.type = resolve(assoc.type);
            }
            // #320 A25: 6.5.1.1p2, no two associations name compatible types.
            // Reported only for types known to be the same: a builtin with
            // the same specifier list, a named tag, or pointers to those, with
            // the same qualifiers.
            if (curDiagnostics) {
                std::function<bool(const std::shared_ptr<TypeNode> &, const std::shared_ptr<TypeNode> &)> same;
                same = [&](const std::shared_ptr<TypeNode> &a, const std::shared_ptr<TypeNode> &b) {
                    if (!a || !b || a->kind != b->kind) return false;
                    switch (a->kind) {
                        case TypeNode::Kind::Builtin:
                            return !a->simple.empty() && a->simple == b->simple && a->qual == b->qual;
                        case TypeNode::Kind::Struct:
                        case TypeNode::Kind::Union:
                            return a->su && b->su && a->su->name.has_value() && b->su->name.has_value()
                                && *a->su->name == *b->su->name && a->qual == b->qual;
                        case TypeNode::Kind::Enum:
                            return !a->text.empty() && a->text == b->text && a->qual == b->qual;
                        case TypeNode::Kind::Pointer:
                            return a->ptrQual == b->ptrQual && same(a->pointee, b->pointee);
                        default:
                            return false;
                    }
                };
                // Qualifiers the type does not record: those of a leading
                // `*` (`int *const`), and those written with a typedef-name
                // (`const IP`, where IP may be a pointer).
                auto qualsUnrecorded = [](const GenericAssociation &a) {
                    if (a.typeName)
                        for (const auto &lp : a.typeName->leadingPointers)
                            if (lp.first != TypeQualifier::None) return true;
                    auto t = a.type;
                    while (t && t->kind == TypeNode::Kind::Pointer) t = t->pointee;
                    return t && t->kind == TypeNode::Kind::Builtin && t->simple.empty()
                        && t->qual != TypeQualifier::None;
                };
                for (size_t i = 0; i < g->assocs.size(); ++i) {
                    const auto &ai = g->assocs[i];
                    if (ai.isDefault || !ai.type || qualsUnrecorded(ai)) continue;
                    auto ti = resolveTypeNameTypedefs(ai.type);
                    for (size_t j = 0; j < i; ++j) {
                        const auto &aj = g->assocs[j];
                        if (aj.isDefault || !aj.type || qualsUnrecorded(aj)
                            || !same(resolveTypeNameTypedefs(aj.type), ti)) continue;
                        if (reportedOnce_.insert(ai.expr.get()).second) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "'_Generic' specifies two compatible types";
                            d.span = ai.typeSpan.value_or(ai.expr ? ai.expr->span : e->span);
                            curDiagnostics->push_back(std::move(d));
                        }
                        break;
                    }
                }
            }
            // compute controlling expression type (do not evaluate it)
            ExprTypeResult ctrl = typeOfExpr(g->controlling);
            // find first association whose type is compatible
            std::shared_ptr<Expr> chosenExpr;
            for (const auto &assoc : g->assocs) {
                if (!assoc.isDefault && assoc.type) {
                    if (genericAssocMatches(assoc.type, ctrl.type)) { chosenExpr = assoc.expr; break; }
                }
            }
            if (!chosenExpr) {
                // use default association
                for (const auto &assoc : g->assocs) {
                    if (assoc.isDefault) { chosenExpr = assoc.expr; break; }
                }
            }
            if (chosenExpr) {
                // type/value category equals that of the chosen expression
                res = typeOfExpr(chosenExpr);
            } else if (curDiagnostics && g->controlling
                       && (g->controlling->kind == Expr::Kind::Ident
                           || g->controlling->kind == Expr::Kind::Cast)) {
                // #317 (from codegen): 6.5.1.1p2, no association is compatible
                // with the controlling type and there is no default. Reported
                // only where that type is known for certain: an object named
                // by an identifier, or a cast, of an arithmetic type spelled
                // with type specifiers. Lvalue conversion drops qualifiers
                // (6.3.2.1p2), as codegen's selection does; codegen keeps its
                // own check for every other controlling expression.
                auto unqual = [](std::shared_ptr<TypeNode> t) {
                    while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
                    return t;
                };
                auto ct = unqual(ctrl.type);
                bool matches = false;
                for (const auto &assoc : g->assocs)
                    if (!assoc.isDefault && assoc.type && typeNodesEqual(unqual(assoc.type), ct))
                        matches = true;
                if (!ctrl.isFunctionDesignator && tcArithKind(ct) >= 0 && !matches
                    && reportedOnce_.insert(e.get()).second) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "no _Generic association matches the controlling type";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                }
            }
            break;
        }
        case Expr::Kind::Call: {
            auto c = std::dynamic_pointer_cast<CallExpr>(e);
            if (!c) break;
            // determine callee type
            ExprTypeResult calleeRes = typeOfExpr(c->callee);
            std::shared_ptr<TypeNode> fnType;
            if (calleeRes.isFunctionDesignator && calleeRes.type && calleeRes.type->kind == TypeNode::Kind::Function) {
                fnType = calleeRes.type;
            } else if (calleeRes.type && calleeRes.type->kind == TypeNode::Kind::Pointer && calleeRes.type->pointee && calleeRes.type->pointee->kind == TypeNode::Kind::Function) {
                fnType = calleeRes.type->pointee;
            }
            // compute argument types
            std::vector<ExprTypeResult> argTypes;
            for (const auto &a : c->args) argTypes.push_back(typeOfExpr(a));
            checkCall(c, fnType, argTypes);   // #317 group B

            // helper: apply default argument promotions to a TypeNode (returns new node)
            auto applyDefaultPromotions = [&](std::shared_ptr<TypeNode> t)->std::shared_ptr<TypeNode> {
                if (!t) return t;
                if (t->kind != TypeNode::Kind::Builtin) return t;
                using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                // promote char/short -> int; float -> double
                if (!t->simple.empty()) {
                    if (t->simple.size() == 1) {
                        if (t->simple[0] == S::Char || t->simple[0] == S::Short) {
                            auto nt = std::make_shared<TypeNode>(); nt->kind = TypeNode::Kind::Builtin; nt->simple.push_back(S::Int); return nt;
                        }
                        if (t->simple[0] == S::Float) {
                            auto nt = std::make_shared<TypeNode>(); nt->kind = TypeNode::Kind::Builtin; nt->simple.push_back(S::Double); return nt;
                        }
                    }
                }
                return t;
            };

            if (fnType) {
                // Determine result type: function returning object -> return type, otherwise void
                if (fnType->element) res.type = fnType->element;
                else res.isVoid = true;
                // If a prototype is present, check the argument count (C 6.5.2.2p2):
                // the number of arguments shall agree with the number of
                // parameters (more are permitted only for a variadic function).
                if (fnType->hasParamTypeList) {
                    size_t pcount = fnType->params.size();
                    bool countBad = fnType->isVariadic
                        ? (argTypes.size() < pcount)
                        : (argTypes.size() != pcount);
                    if (countBad && curDiagnostics) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.category = Diagnostic::Category::Semantic;
                        d.message = (argTypes.size() > pcount && !fnType->isVariadic)
                            ? "too many arguments to function call"
                            : "argument count does not match function prototype";
                        // #28: actionable fix hint with the expected arity.
                        d.hint = "function expects "
                            + std::to_string(pcount)
                            + (fnType->isVariadic ? " or more arguments"
                               : (pcount == 1 ? " argument" : " arguments"));
                        d.span = e->span; curDiagnostics->push_back(std::move(d));
                    }
                    // Per-argument type compatibility (C 6.5.2.2p2 via the
                    // 6.5.16.1 assignment constraints). Modelling the full
                    // implicit-conversion lattice (int<->long ranks, 0->pointer
                    // null constants, void* interconversion) accurately is out
                    // of scope, so only combinations that no implicit
                    // conversion permits are rejected (#27):
                    //   - pointer/array/function argument for an arithmetic
                    //     parameter (except _Bool, which accepts any scalar);
                    //   - struct/union argument for a non-struct parameter, or
                    //     vice versa.
                    // Anything unknown or unresolved on either side is skipped,
                    // so well-formed code is never rejected.
                    if (!countBad && curDiagnostics) {
                        std::string calleeName;
                        if (c->callee && c->callee->kind == Expr::Kind::Ident) {
                            if (auto cid = std::dynamic_pointer_cast<IdentifierExpr>(c->callee))
                                calleeName = cid->name;
                        }
                        const std::string calleeDesc = calleeName.empty()
                            ? "function" : ("'" + calleeName + "'");
                        auto isBoolBuiltin = [](const std::shared_ptr<TypeNode> &t) {
                            if (!t || t->kind != TypeNode::Kind::Builtin) return false;
                            using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                            for (auto s : t->simple) if (s == S::Bool) return true;
                            return false;
                        };
                        for (size_t i = 0; i < pcount && i < argTypes.size(); ++i) {
                            const auto &paramT = fnType->params[i];
                            const auto &argT = argTypes[i].type;
                            if (!paramT || !argT) continue;
                            bool argPtrish = tcIsPointer(argT) || tcIsArray(argT)
                                          || tcIsFunction(argT);
                            // Positive classification only: an empty/unknown
                            // TypeNode (unresolved typedef, best-effort param)
                            // must not count as arithmetic or scalar here.
                            auto positivelyArith = [](const std::shared_ptr<TypeNode> &t) {
                                return tcIsArithmetic(t)
                                    && (t->kind == TypeNode::Kind::Enum
                                        || !t->simple.empty());
                            };
                            std::string why, hint;
                            if (argPtrish && positivelyArith(paramT)
                                && !isBoolBuiltin(paramT)) {
                                why = "makes an arithmetic value from a pointer"
                                      " without a cast";
                                hint = "cast the argument explicitly if the"
                                       " conversion is intended";
                            } else if (tcIsStructOrUnion(argT)
                                       && (positivelyArith(paramT)
                                           || tcIsPointer(paramT))) {
                                why = "has incompatible type";
                                hint = "a struct/union cannot convert to a"
                                       " scalar parameter";
                            } else if (tcIsStructOrUnion(paramT)
                                       && (positivelyArith(argT)
                                           || tcIsPointer(argT))) {
                                why = "has incompatible type";
                                hint = "a scalar cannot convert to a"
                                       " struct/union parameter";
                            }
                            // #320: the rest of 6.5.16.1p1 (6.5.2.2p2).
                            if (why.empty() && i < c->args.size())
                                why = assignMismatch(paramT, argTypes[i], c->args[i]);
                            if (why.empty()) continue;
                            Diagnostic d;
                            d.severity = Diagnostic::Severity::Error;
                            d.message = "passing argument " + std::to_string(i + 1)
                                + " of " + calleeDesc + " " + why;
                            d.hint = hint;
                            // #219: a parenthesized argument at its `(`, as host cc
                            d.span = (i < c->args.size() && c->args[i])
                                ? c->args[i]->parenSpan.value_or(c->args[i]->span) : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    }
                } else {
                    // no prototype: apply default promotions to arguments (no diagnostic)
                    for (size_t i = 0; i < argTypes.size(); ++i) {
                        if (argTypes[i].type) argTypes[i].type = applyDefaultPromotions(argTypes[i].type);
                    }
                }
            } else {
                // Result type is the function's return type, but we couldn't
                // model the callee type. Only diagnose a non-callable object
                // when we *positively* know the callee is a non-function,
                // non-pointer object (avoid false positives on unmodelled
                // callee expressions whose type we left null).
                res.isVoid = true;
                // #324: a pointer to an object type (6.5.2.2p1 wants a pointer
                // to function); its pointee must be positively known too.
                auto pointeeIsObject = [](const std::shared_ptr<TypeNode>& p) {
                    return tcIsVoid(p) || tcIsArithmetic(p) || tcIsPointer(p)
                        || tcIsStructOrUnion(p) || tcIsArray(p);
                };
                bool objectPointer = calleeRes.type
                    && calleeRes.type->kind == TypeNode::Kind::Pointer
                    && pointeeIsObject(calleeRes.type->pointee);
                if (curDiagnostics && calleeRes.type
                    && (objectPointer
                        || (calleeRes.type->kind != TypeNode::Kind::Pointer
                            && calleeRes.type->kind != TypeNode::Kind::Function
                            && (tcIsArithmetic(calleeRes.type) || tcIsStructOrUnion(calleeRes.type) || tcIsArray(calleeRes.type)
                                || tcIsVoid(calleeRes.type))))) {   // #324: `(*vp)()`
                    Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "called object is not a function or function pointer"; d.span = c->callee ? c->callee->span : e->span; curDiagnostics->push_back(std::move(d));
                }
            }
            break;
        }
        case Expr::Kind::Member: {
            auto m = std::dynamic_pointer_cast<MemberExpr>(e);
            if (!m) break;
            ExprTypeResult baseRes = typeOfExpr(m->base);
            std::shared_ptr<StructOrUnionSpecifier> suSpec;
            bool baseIsLvalue = baseRes.isLvalue;
            if (m->isArrow) {
                // base must be pointer to struct/union. Only diagnose when we
                // positively know the base is a non-pointer (or a pointer to a
                // non-struct/union); leave unknown types alone.
                if (baseRes.type && baseRes.type->kind != TypeNode::Kind::Pointer) {
                    if (curDiagnostics) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "left operand of '->' must be pointer to struct/union"; d.span = m->base ? m->base->span : e->span; curDiagnostics->push_back(std::move(d));
                    }
                } else if (baseRes.type && baseRes.type->kind == TypeNode::Kind::Pointer && baseRes.type->pointee
                           && baseRes.type->pointee->kind != TypeNode::Kind::Struct && baseRes.type->pointee->kind != TypeNode::Kind::Union) {
                    if (curDiagnostics) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "left operand of '->' must point to struct/union type"; d.span = m->base ? m->base->span : e->span; curDiagnostics->push_back(std::move(d));
                    }
                } else if (baseRes.type && baseRes.type->kind == TypeNode::Kind::Pointer && baseRes.type->pointee) {
                    suSpec = baseRes.type->pointee->su;
                    baseIsLvalue = true; // result is lvalue
                    // #320: 6.5.2.3p2, the pointer shall point to a complete
                    // struct/union (one that is never completed is reported).
                    if (curDiagnostics && tcIsKnownIncomplete(baseRes.type->pointee, structUnionTagDefs)
                        && reportedOnce_.insert(e.get()).second) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "member access into incomplete type '"
                            + tcTagName(baseRes.type->pointee) + "'";
                        d.span = m->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                }
            } else {
                // '.' operator: base must have struct/union type. Only diagnose
                // when the base type is positively a non-struct/union; leave an
                // unknown (null) base type alone to avoid false positives.
                if (baseRes.type && baseRes.type->kind != TypeNode::Kind::Struct && baseRes.type->kind != TypeNode::Kind::Union) {
                    if (curDiagnostics) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "left operand of '.' must be struct or union type"; d.span = m->base ? m->base->span : e->span; curDiagnostics->push_back(std::move(d));
                    }
                } else if (baseRes.type) {
                    suSpec = baseRes.type->su;
                }
            }

            if (suSpec) {
                // find member by name
                bool found = false;
                bool anyAnonymous = false; // anonymous (unnamed) member present
                for (const auto &member : suSpec->members) {
                    if (member.declarators.empty()) anyAnonymous = true;
                    for (const auto &sd : member.declarators) {
                        if (!sd.declarator) { anyAnonymous = true; continue; }
                        std::string mname = sd.declarator->id.name;
                        // #320: an array (or other derived) member's name is on
                        // its inner identifier declarator.
                        if (mname.empty()) mname = declaratorName(sd.declarator);
                        if (mname.empty()) { anyAnonymous = true; continue; }
                        if (mname == m->member) {
                            // build member type from member.specifiers + sd.declarator.
                            // #262: canonicalTypeRepr resolves a typedef-name to
                            // its type (as for an identifier), so a member of
                            // typedef'd struct/union type is a struct/union here.
                            auto mt = canonicalTypeRepr(member.specifiers, sd.declarator);
                            if (mt) {
                                res.type = mt;
                                res.isLvalue = baseIsLvalue;
                                // 6.5.3.2p1: a bit-field member has no address.
                                res.isBitfield = sd.bitfieldWidth.has_value();
                            }
                            found = true;
                            break;
                        }
                    }
                    if (found) break;
                }
                // Only diagnose a missing member when we have a complete type
                // (a body) and no anonymous members (whose own members would be
                // promoted into this scope and which we don't model here).
                if (!found && curDiagnostics && suSpec->hasBody && !anyAnonymous) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error; d.message = "no member named '" + m->member + "' in object"; d.span = m->span; curDiagnostics->push_back(std::move(d));
                }
            }
            break;
        }
        case Expr::Kind::PostfixUnary: {
            auto pu = std::dynamic_pointer_cast<PostfixUnaryExpr>(e);
            if (!pu) break;
            ExprTypeResult baseRes = typeOfExpr(pu->base);
            // C 6.5.2.4p1: the operand shall be a modifiable lvalue with
            // arithmetic or pointer type. We only emit a diagnostic when we
            // positively know the operand type is unsuitable (a non-arithmetic,
            // non-pointer object such as a struct/union/array, or a const
            // object). Unknown types are left alone to avoid false positives.
            // #239: an operand that is an rvalue by its kind (`3++`, `f()++`)
            // is reported at the operator, as host cc does.
            if (curDiagnostics && isDefinitelyRvalue(pu->base)) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "operand of postfix ++/-- must be a modifiable lvalue";
                d.span = pu->opSpan;
                curDiagnostics->push_back(std::move(d));
            } else if (curDiagnostics && baseRes.type) {
                bool okType = tcIsArithmetic(baseRes.type) || tcIsPointer(baseRes.type);
                if (!okType && (tcIsStructOrUnion(baseRes.type) || tcIsArray(baseRes.type) || tcIsVoid(baseRes.type) || tcIsFunction(baseRes.type))) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "operand of postfix ++/-- must have arithmetic or pointer type";
                    d.span = pu->base ? pu->base->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (okType && baseRes.isConst) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "cannot modify a const-qualified object";
                    d.span = pu->base ? pu->base->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (tcIsPointer(baseRes.type)
                           && tcIsKnownIncomplete(baseRes.type->pointee, structUnionTagDefs)
                           && reportedOnce_.insert(e.get()).second) {
                    // #320: 6.5.2.4p2 makes p++ the additive operation, whose
                    // pointer shall point to a complete object type (6.5.6p2).
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "arithmetic on a pointer to an incomplete type";
                    d.span = pu->base ? pu->base->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                }
            }
            // result has the value of the operand (not an lvalue)
            res.type = baseRes.type;
            res.isLvalue = false;
            break;
        }
        case Expr::Kind::CompoundLiteral: {
            auto cl = std::dynamic_pointer_cast<CompoundLiteral>(e);
            if (!cl) break;
            // #236: a typedef-name in the type name is resolved first, so the
            // literal has that type (and an array of unknown size is completed
            // below on a copy, not on the typedef).
            resolveCompoundLiteralType(cl);   // #295
            // #289: the parameter types of its function layers (a call through
            // an element is visited before the literal itself).
            fillCompoundLiteralFunctionParams(*this, cl);
            // #235: `(char[]){ "abc" }` is initialized by the string (6.7.9p14).
            if (cl->type && cl->init) unbraceStringInitializer(cl->type, cl->init);
            // The type of a compound literal is the specified type; the result is an lvalue.
            if (cl->type) {
                res.type = cl->type;
                res.isLvalue = true;
                // #240: `(const T){…}` designates a const-qualified object, as a
                // const declaration does (specsDeclObjectIsConst); an array or
                // pointer type name qualifies its elements or pointee instead.
                res.isConst = cl->typeName && cl->typeName->leadingPointers.empty()
                    && specsDeclObjectIsConst(cl->typeName->specs, cl->typeName->absDecl)
                    && cl->type->kind != TypeNode::Kind::Array
                    && cl->type->kind != TypeNode::Kind::Pointer;
                // An array of unknown size is completed from the initializer
                // (6.7.9p22): designators, brace elision and a braced string
                // literal count as for a declaration (#232).
                if (res.type->kind == TypeNode::Kind::Array && !res.type->sizeExpr.has_value() && cl->init) {
                    if (auto len = completedArrayLength(res.type, cl->init, *this)) {
                        auto il = std::make_shared<IntegerLiteral>();
                        il->kind = Expr::Kind::Integer;
                        il->value = *len;
                        il->raw = std::to_string(*len);
                        res.type->sizeExpr = il;
                    }
                }
            }
            break;
        }
        case Expr::Kind::Index: {
            auto ix = std::dynamic_pointer_cast<IndexExpr>(e);
            if (!ix) break;
            ExprTypeResult baseRes = typeOfExpr(ix->base);
            ExprTypeResult indexRes = typeOfExpr(ix->index);
            // result is the element/pointee type and is an lvalue
            auto elementOf = [](const std::shared_ptr<TypeNode> &t) -> std::shared_ptr<TypeNode> {
                if (!t) return nullptr;
                if (t->kind == TypeNode::Kind::Array) return t->element;
                if (t->kind == TypeNode::Kind::Pointer) return t->pointee;
                return nullptr;
            };
            if (auto el = elementOf(baseRes.type)) {
                res.type = el;
                res.isLvalue = true;
            } else if (auto el2 = elementOf(indexRes.type)) {
                // #239: E1[E2] is (*((E1)+(E2))), so `1[a]` is as valid (6.5.2.1p2).
                res.type = el2;
                res.isLvalue = true;
            }
            if (res.type) {
                // #320: 6.5.2.1p1, the operand other than the pointer shall
                // have integer type; a floating one is reported at the `[`.
                const auto &other = elementOf(baseRes.type) ? indexRes.type : baseRes.type;
                if (curDiagnostics && tcIsKnownFloating(other) && reportedOnce_.insert(e.get()).second) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "array subscript is not an integer";
                    d.span = ix->bracketSpan;
                    curDiagnostics->push_back(std::move(d));
                }
            } else if (curDiagnostics && baseRes.type && indexRes.type
                       && (tcIsArithmetic(baseRes.type) || tcIsStructOrUnion(baseRes.type))
                       && (tcIsArithmetic(indexRes.type) || tcIsStructOrUnion(indexRes.type))) {
                // #239: 6.5.2.1p1, one operand shall be a pointer (an array
                // converts to one); reported only when both types are known not
                // to be, at the `[`, as host cc does.
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "subscripted value is not an array or pointer";
                d.span = ix->bracketSpan;
                curDiagnostics->push_back(std::move(d));
            }
            break;
        }
        case Expr::Kind::Cast: {
            auto cx = std::dynamic_pointer_cast<CastExpr>(e);
            if (!cx) break;
            // #253: a typedef-name in the type name is resolved first, as for a
            // compound literal (#236), so the cast has that type: `(ip)b + 1`
            // for `typedef int *ip;` moves sizeof(int) bytes.
            if (cx->type) cx->type = resolveTypeNameTypedefs(cx->type);
            // #296: a parenthesized abstract declarator names the full type, as
            // for a _Generic association (#263) and a compound literal: the
            // parser's type loses a function layer's parameters, so
            // `((int (*)(int))v)(2)` had no callee type to call through.
            if (cx->typeName && cx->typeName->absDecl && cx->typeName->leadingPointers.empty())
                if (auto full = canonicalTypeRepr(cx->typeName->specs, cx->typeName->absDecl))
                    if (full->kind == TypeNode::Kind::Pointer) cx->type = full;
            ExprTypeResult opRes = typeOfExpr(cx->expr); // drive diagnostics on the operand
            // #320 A22: 6.5.4p2, the type name shall be void or a scalar type.
            if (curDiagnostics && cx->type) {
                auto tt = resolveTypeNameTypedefs(cx->type);
                while (tt && tt->kind == TypeNode::Kind::Qualified && tt->pointee) tt = tt->pointee;
                if ((tcIsStructOrUnion(tt) || (tt && tt->kind == TypeNode::Kind::Array))
                    && reportedOnce_.insert(e.get()).second) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "conversion to non-scalar type requested";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                    res.type = cx->type;
                    break;
                }
            }
            // 6.5.4p2-4: a pointer may not be cast to a floating type, nor a
            // floating value to a pointer (only the 6.3.2.3 integer<->pointer
            // conversions are permitted). Reject the pointer<->floating cast.
            if (curDiagnostics && cx->type) {
                bool targetFloat = tcIsArithmetic(cx->type)
                    && (tcArithKind(cx->type) == 2 || tcArithKind(cx->type) == 3);
                bool opFloat = tcIsArithmetic(opRes.type)
                    && (tcArithKind(opRes.type) == 2 || tcArithKind(opRes.type) == 3);
                if ((tcIsPointer(cx->type) && opFloat)
                    || (targetFloat && tcIsPointer(opRes.type))) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "pointer cannot be cast to or from a floating type";
                    // #212: at the operand, as host cc reports it (the cast's
                    // own span now starts at its `(`).
                    d.span = cx->expr ? cx->expr->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (tcIsKnownScalar(cx->type)
                           && (tcIsStructOrUnion(opRes.type) || tcIsVoid(opRes.type))) {
                    // #240: 6.5.4p2, the operand of a cast to a scalar type
                    // shall have scalar type; at the operand, as host cc.
                    // #320: a void operand (`(int)g()`) is not scalar either.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "operand of cast must have scalar type";
                    d.span = cx->expr ? cx->expr->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                }
            }
            res.type = cx->type;        // value of the cast has the target type
            res.isLvalue = false;
            break;
        }
        case Expr::Kind::Unary: {
            auto ue = std::dynamic_pointer_cast<UnaryExpr>(e);
            if (!ue) break;
            ExprTypeResult sub = typeOfExpr(ue->rhs);
            if (ue->op == "*") {
                // C 6.5.3.2p2: operand of unary '*' shall be a pointer.
                if (sub.type && tcIsPointer(sub.type)) {
                    res.type = sub.type->pointee;
                    res.isLvalue = true;
                } else if (curDiagnostics && sub.type && !tcIsArray(sub.type) && !tcIsFunction(sub.type)
                           && (tcIsArithmetic(sub.type) || tcIsStructOrUnion(sub.type))) {
                    // #239: an operand known not to be a pointer (an array or a
                    // function designator converts to one) is reported at the
                    // `*`, as host cc does; codegen used to emit an invalid module.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "indirection requires a pointer operand";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                }
            } else if (ue->op == "&") {
                // 6.5.3.2p1: the operand of unary & shall not designate a
                // bit-field nor a register-declared object.
                if (curDiagnostics && sub.isBitfield) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "cannot take the address of a bit-field";
                    d.span = ue->rhs ? ue->rhs->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && sub.isRegister) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "cannot take the address of a register-declared object";
                    d.span = ue->rhs ? ue->rhs->span : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && isDefinitelyRvalue(ue->rhs)
                           && reportedOnce_.insert(e.get()).second) {
                    // #320: 6.5.3.2p1, the operand shall be a function
                    // designator, the result of [] or unary *, or an lvalue;
                    // one that is an rvalue by its kind (`&(x + 1)`) is
                    // reported at the `&`, as host cc does.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "cannot take the address of an rvalue";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                }
                // result is a pointer to the operand's type
                auto p = std::make_shared<TypeNode>();
                p->kind = TypeNode::Kind::Pointer;
                p->pointee = sub.type;
                res.type = p;
            } else if (ue->op == "+" || ue->op == "-" || ue->op == "~") {
                // 6.5.3.3p1: the operand of unary + and - shall have arithmetic
                // type, and that of ~ integer type. Like prefix ++/-- below,
                // reject only an operand positively classified as wrong, never
                // an unknown type (#211).
                if (curDiagnostics && sub.type) {
                    bool clearlyNotArith = tcIsPointer(sub.type) || tcIsStructOrUnion(sub.type)
                        || tcIsArray(sub.type) || tcIsVoid(sub.type) || tcIsFunction(sub.type);
                    bool floating = tcIsArithmetic(sub.type)
                        && (tcArithKind(sub.type) == 2 || tcArithKind(sub.type) == 3);
                    bool isTilde = ue->op == "~";
                    if (clearlyNotArith || (isTilde && floating)) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "operand of unary '" + ue->op + "' must have "
                            + (isTilde ? "integer" : "arithmetic") + " type";
                        d.span = e->span;   // at the operator, as host cc reports it
                        curDiagnostics->push_back(std::move(d));
                    }
                }
                res.type = sub.type;
            } else if (ue->op == "!") {
                // 6.5.3.3p1: the operand of ! shall have scalar type (an array or
                // a function decays to a pointer). Reject only a struct, union or
                // void operand (#211).
                if (curDiagnostics && sub.type
                    && (tcIsStructOrUnion(sub.type) || tcIsVoid(sub.type))) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "operand of unary '!' must have scalar type";
                    d.span = e->span;   // at the operator, as host cc reports it
                    curDiagnostics->push_back(std::move(d));
                }
                auto tn = std::make_shared<TypeNode>();
                tn->kind = TypeNode::Kind::Builtin;
                tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                res.type = tn;
            } else if (ue->op == "++" || ue->op == "--") {
                // 6.5.3.1p1: the operand of prefix ++/-- shall be a modifiable
                // lvalue of arithmetic or pointer type. Mirror the postfix check.
                if (curDiagnostics && isDefinitelyRvalue(ue->rhs)) {   // #239
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "operand of prefix ++/-- must be a modifiable lvalue";
                    d.span = e->span;   // at the operator, as host cc reports it
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && sub.type) {
                    bool okType = tcIsArithmetic(sub.type) || tcIsPointer(sub.type);
                    if (!okType && (tcIsStructOrUnion(sub.type) || tcIsArray(sub.type)
                                    || tcIsVoid(sub.type) || tcIsFunction(sub.type))) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "operand of prefix ++/-- must have arithmetic or pointer type";
                        d.span = ue->rhs ? ue->rhs->span : e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if (okType && sub.isConst) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "cannot modify a const-qualified object";
                        d.span = ue->rhs ? ue->rhs->span : e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if (tcIsPointer(sub.type)
                               && (tcIsKnownIncomplete(sub.type->pointee, structUnionTagDefs)
                                   || tcIsFunction(sub.type->pointee))
                               && reportedOnce_.insert(e.get()).second) {
                        // #320: 6.5.3.1p2 makes ++v the additive operation, whose
                        // pointer shall point to a complete object type (6.5.6p2).
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = tcIsFunction(sub.type->pointee)
                                        ? "arithmetic on a pointer to a function type"
                                        : "arithmetic on a pointer to an incomplete type";
                        d.span = ue->rhs ? ue->rhs->span : e->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                }
                res.type = sub.type;
                res.isLvalue = false;
            } else {
                res.type = sub.type;
            }
            break;
        }
        case Expr::Kind::Ternary: {
            auto te = std::dynamic_pointer_cast<TernaryExpr>(e);
            if (!te) break;
            ExprTypeResult condRes = typeOfExpr(te->cond);
            ExprTypeResult thenRes = typeOfExpr(te->thenExpr);
            ExprTypeResult elseRes = typeOfExpr(te->elseExpr);
            // C 6.5.15p2: the first operand shall have scalar type. Only reject
            // when we positively classify it as a non-scalar (struct/union/
            // void); an array decays to a pointer (6.3.2.1p3, #319); an unknown
            // type is left alone.
            if (curDiagnostics && condRes.type
                && (tcIsStructOrUnion(condRes.type) || tcIsVoid(condRes.type))) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "first operand of '?:' must have scalar type";
                d.span = te->cond ? te->cond->span : e->span;
                curDiagnostics->push_back(std::move(d));
            }
            // #320: 6.5.15p3, a struct/union operand pairs only with a
            // struct/union; reported when the other is known arithmetic.
            auto structVsArith = [](const ExprTypeResult &a, const ExprTypeResult &b) {
                return tcIsStructOrUnion(a.type) && tcIsKnownScalar(b.type) && !tcIsPointer(b.type);
            };
            // A14: nor does a pointer pair with a floating operand.
            auto ptrVsFloat = [](const ExprTypeResult &a, const ExprTypeResult &b) {
                return (tcIsPointer(a.type) || (a.type && a.type->kind == TypeNode::Kind::Array)
                        || tcIsFunction(a.type) || a.isFunctionDesignator)
                    && tcIsKnownFloating(b.type);
            };
            if (curDiagnostics && (structVsArith(thenRes, elseRes) || structVsArith(elseRes, thenRes)
                                   || ptrVsFloat(thenRes, elseRes) || ptrVsFloat(elseRes, thenRes))
                && reportedOnce_.insert(e.get()).second) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "second and third operands of '?:' have incompatible types";
                d.span = e->span;
                curDiagnostics->push_back(std::move(d));
            }
            // result type: keep it simple — prefer the 'then' branch's type.
            res.type = thenRes.type ? thenRes.type : elseRes.type;
            break;
        }
        case Expr::Kind::Binary: {
            auto be = std::dynamic_pointer_cast<BinaryExpr>(e);
            if (!be) break;
            const std::string &op = be->op;
            ExprTypeResult lhs = typeOfExpr(be->lhs);
            ExprTypeResult rhs = typeOfExpr(be->rhs);

            // Assignment operators (simple and compound). C 6.5.16p2/p3: the
            // left operand shall be a modifiable lvalue.
            bool isAssign = (op == "=" || op == "+=" || op == "-=" || op == "*="
                             || op == "/=" || op == "%=" || op == "<<=" || op == ">>="
                             || op == "&=" || op == "^=" || op == "|=");
            if (isAssign) {
                if (curDiagnostics && isDefinitelyRvalue(be->lhs)) {
                    // #290: a left operand that is an rvalue by its kind
                    // (`(p + 1) = 0`, `f() = 0`, `(int)x = 1`) is not an
                    // lvalue at all; in host cc's words, at the operator (a
                    // cast too, which host cc reports at its `(`).
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = (be->lhs->kind == Expr::Kind::Cast)
                        ? "assignment to cast is illegal, lvalue casts are not supported"
                        : "expression is not assignable";
                    d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && lhs.type) {
                    // 6.3.2.1p1: a modifiable lvalue is an lvalue that is not an
                    // array type, not incomplete, and not const-qualified.
                    if (tcIsArray(lhs.type)) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "array type is not assignable";
                        d.span = be->lhs ? be->lhs->span : e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if (tcIsFunction(lhs.type)) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "expression is not assignable";
                        d.span = be->lhs ? be->lhs->span : e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if (lhs.isConst) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "cannot assign to a const-qualified object";
                        // #240: at the assignment operator, as host cc reports it.
                        d.span = be->opSpan.begin.line > 0 ? be->opSpan
                            : (be->lhs ? be->lhs->span : e->span);
                        curDiagnostics->push_back(std::move(d));
                    } else if (op == "=" && tcPointeesIncompatible(lhs.type, rhs.type)) {
                        // 6.5.16.1p1: assigning between pointers to incompatible
                        // object types (no void* side, no null constant) needs a
                        // cast.
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "assignment to incompatible pointer type";
                        d.span = e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if (op == "=" && tcIsKnownScalar(lhs.type) && tcIsStructOrUnion(rhs.type)) {
                        // #240: 6.5.16.1p1, a scalar is not assigned from a
                        // struct/union; at the operator, as host cc reports it.
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "assigning a struct/union value to a scalar object";
                        d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if (op == "=" && tcIsStructOrUnion(lhs.type) && tcIsKnownScalar(rhs.type)
                               && !tcIsPointer(rhs.type)) {
                        // #320: 6.5.16.1p1, a struct/union is assigned only from
                        // a compatible struct/union; an arithmetic value is
                        // reported at the operator.
                        if (reportedOnce_.insert(e.get()).second) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "assigning a scalar value to a struct/union object";
                            d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if (std::string why; op == "=" && !(why = assignMismatch(lhs.type, rhs, be->rhs)).empty()) {
                        // #320: the rest of 6.5.16.1p1, at the operator.
                        if (reportedOnce_.insert(e.get()).second) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "assignment " + why;
                            d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if ((op == "+=" || op == "-=")
                               && (tcIsStructOrUnion(lhs.type) || tcIsStructOrUnion(rhs.type))) {
                        // #320: 6.5.16.2p1, += and -= take arithmetic operands
                        // or a pointer and an integer; a struct/union operand
                        // is reported at the left operand.
                        if (reportedOnce_.insert(e.get()).second) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "operand of '" + op + "' must have arithmetic or pointer type";
                            d.span = be->lhs ? be->lhs->span : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if ((op == "%=" || op == "<<=" || op == ">>=" || op == "&="
                                || op == "|=" || op == "^=")
                               && (tcIsKnownNonInteger(lhs.type) || tcIsKnownNonInteger(rhs.type))) {
                        // #317: 6.5.16.2p2, the operands are those the binary
                        // operator allows: integer types for % << >> & ^ |.
                        if (reportedOnce_.insert(e.get()).second) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "operands of '" + op + "' must have integer type";
                            d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if (op != "=" && op != "+=" && op != "-=") {
                        // 6.5.16.2p1: every compound operator other than += / -=
                        // requires both operands to have arithmetic type. Reject
                        // a positively non-arithmetic (pointer/struct/array) left
                        // operand.
                        if (tcIsPointer(lhs.type) || tcIsStructOrUnion(lhs.type)
                            || tcIsArray(lhs.type)) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "operand of '" + op + "' must have arithmetic type";
                            d.span = be->lhs ? be->lhs->span : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if ((op == "+=" || op == "-=") && tcIsPointer(lhs.type)
                               && rhs.type && !tcIsArithmetic(rhs.type)) {
                        // 6.5.16.2p1: pointer += / -= requires an integer right
                        // operand. (Only flag a positively non-arithmetic rhs.)
                        if (tcIsPointer(rhs.type) || tcIsStructOrUnion(rhs.type)
                            || tcIsArray(rhs.type)) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "operand of '" + op + "' must have integer type";
                            d.span = be->rhs ? be->rhs->span : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if (op == "+=" && tcIsPointer(lhs.type) && tcIsKnownFloating(rhs.type)
                               && reportedOnce_.insert(e.get()).second) {
                        // #320: 6.5.16.2p1, likewise a floating right operand.
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "operand of '" + op + "' must have integer type";
                        d.span = be->rhs ? be->rhs->span : e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else if ((op == "+=" || op == "-=") && tcIsPointer(lhs.type)
                               && (tcIsKnownIncomplete(lhs.type->pointee, structUnionTagDefs)
                                   || tcIsFunction(lhs.type->pointee))
                               && reportedOnce_.insert(e.get()).second) {
                        // #320: 6.5.16.2p1 takes the pointer of 6.5.6p2, which
                        // shall point to a complete object type.
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = tcIsFunction(lhs.type->pointee)
                                        ? "arithmetic on a pointer to a function type"
                                        : "arithmetic on a pointer to an incomplete type";
                        d.span = e->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                }
                // result type/value category: the type of the left operand
                // (after lvalue conversion); not an lvalue.
                res.type = lhs.type;
                res.isLvalue = false;
                break;
            }

            // 6.5.6p2: a pointer operand of an additive operator shall point to a
            // *complete* object type. Flag a pointer to a never-defined named
            // struct/union tag (conservative: named tags only) or, #320, to void.
            auto pointeeIncomplete = [this](const std::shared_ptr<TypeNode> &t) -> bool {
                return tcIsPointer(t) && tcIsKnownIncomplete(t->pointee, structUnionTagDefs);
            };
            // #320: a function designator converts to a pointer to a function,
            // which is not a pointer to an object type (6.5.6p2).
            auto functionPointer = [](const ExprTypeResult &r) {
                return r.isFunctionDesignator || tcIsFunction(r.type)
                    || (tcIsPointer(r.type) && tcIsFunction(r.type->pointee));
            };
            // Additive operators: C 6.5.6p2 — for '+', at most one operand may
            // be a pointer; adding two pointers is a constraint violation.
            if (op == "+") {
                if (curDiagnostics && tcIsPointer(lhs.type) && tcIsPointer(rhs.type)) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid operands to binary '+' (two pointers)";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics
                           && (pointeeIncomplete(lhs.type) || pointeeIncomplete(rhs.type))) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "arithmetic on a pointer to an incomplete type";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && (functionPointer(lhs) || functionPointer(rhs))
                           && reportedOnce_.insert(e.get()).second) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "arithmetic on a pointer to a function type";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics
                           && (tcIsStructOrUnion(lhs.type) || tcIsStructOrUnion(rhs.type))) {
                    // #240: 6.5.6p2, a struct/union operand is neither
                    // arithmetic nor a pointer; at the operator, as host cc.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid operands to binary '+'";
                    d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics
                           && ((tcIsPointer(lhs.type) && tcIsKnownFloating(rhs.type))
                               || (tcIsKnownFloating(lhs.type) && tcIsPointer(rhs.type)))
                           && reportedOnce_.insert(e.get()).second) {
                    // #320: 6.5.6p2, the operand added to a pointer shall have
                    // integer type; a floating one is reported at the operator.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid operands to binary '+'";
                    d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                    curDiagnostics->push_back(std::move(d));
                }
                // result type heuristic
                // #284: an array operand converts to a pointer to its element
                // (6.3.2.1p3), so `n + arr` and `arr + n` have that pointer type.
                auto arrayToPointer = [](const std::shared_ptr<TypeNode> &t) {
                    auto p = std::make_shared<TypeNode>();
                    p->kind = TypeNode::Kind::Pointer;
                    p->pointee = t->element;
                    return p;
                };
                if (tcIsPointer(lhs.type)) res.type = lhs.type;
                else if (tcIsPointer(rhs.type)) res.type = rhs.type;
                else if (tcIsArray(lhs.type)) res.type = arrayToPointer(lhs.type);
                else if (tcIsArray(rhs.type)) res.type = arrayToPointer(rhs.type);
                else res.type = lhs.type ? lhs.type : rhs.type;
                break;
            }
            // Subtraction and other binary ops: just propagate a best-effort
            // result type without new diagnostics.
            if (op == "-") {
                // #320: 6.5.6p3, a pointer operand of '-' points to a complete
                // object type: not to an incomplete type or a function (a
                // function designator converts to such a pointer).
                if (curDiagnostics && (functionPointer(lhs) || functionPointer(rhs))
                    && reportedOnce_.insert(e.get()).second) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "arithmetic on a pointer to a function type";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && tcIsPointer(lhs.type) && tcIsPointer(rhs.type)
                           && (pointeeIncomplete(lhs.type) || pointeeIncomplete(rhs.type))
                           && reportedOnce_.insert(e.get()).second) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "arithmetic on a pointer to an incomplete type";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                }
                if (tcIsPointer(lhs.type) && tcIsPointer(rhs.type)) {
                    // 6.5.6p3: both operands must point to compatible object
                    // types; subtracting int* and double* is a constraint
                    // violation.
                    if (curDiagnostics && tcPointeesIncompatible(lhs.type, rhs.type)) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "subtraction of pointers to incompatible types";
                        d.span = e->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                    // pointer difference -> integer (ptrdiff_t); leave as int-ish
                    auto tn = std::make_shared<TypeNode>();
                    tn->kind = TypeNode::Kind::Builtin;
                    tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Long);
                    res.type = tn;
                } else if ((tcIsPointer(lhs.type) || tcIsArray(lhs.type))
                           && (tcIsPointer(rhs.type) || tcIsArray(rhs.type))) {
                    // #320: an array operand converts to a pointer (6.3.2.1p3),
                    // so `end - a` is a pointer difference too (ptrdiff_t), not
                    // a pointer; the equality check relies on that type.
                    auto tn = std::make_shared<TypeNode>();
                    tn->kind = TypeNode::Kind::Builtin;
                    tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Long);
                    res.type = tn;
                } else if (tcIsPointer(lhs.type)) {
                    if (curDiagnostics && pointeeIncomplete(lhs.type)) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "arithmetic on a pointer to an incomplete type";
                        d.span = e->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                    res.type = lhs.type;
                } else {
                    // #320: 6.5.6p3, a pointer (or array) right operand needs a
                    // pointer left operand; `1 - p` is reported at the operator.
                    if (curDiagnostics && (tcIsPointer(rhs.type) || tcIsArray(rhs.type))
                        && !tcIsArray(lhs.type) && tcIsKnownScalar(lhs.type)
                        && reportedOnce_.insert(e.get()).second) {
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "invalid operands to binary '-'";
                        d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                        curDiagnostics->push_back(std::move(d));
                    }
                    res.type = lhs.type ? lhs.type : rhs.type;
                }
                break;
            }
            // Relational/equality/logical -> int result.
            if (op == "<" || op == ">" || op == "<=" || op == ">=" || op == "=="
                || op == "!=" || op == "&&" || op == "||") {
                if (curDiagnostics) {
                    if (op == "&&" || op == "||") {
                        // 6.5.13p2 / 6.5.14p2: both operands shall be scalar.
                        // Reject a positively non-scalar (struct/union/void)
                        // operand; an array decays to a pointer (6.3.2.1p3, #319).
                        auto nonScalar = [](const std::shared_ptr<TypeNode> &t) {
                            return tcIsStructOrUnion(t) || tcIsVoid(t);
                        };
                        if (nonScalar(lhs.type) || nonScalar(rhs.type)) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "operand of '" + op + "' must have scalar type";
                            d.span = e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    } else if (tcPointeesIncompatible(lhs.type, rhs.type)) {
                        // 6.5.8p2 (relational) / 6.5.9p2 (equality): comparing
                        // pointers to incompatible object types (no void* side,
                        // no null constant) is a constraint violation.
                        Diagnostic d; d.severity = Diagnostic::Severity::Error;
                        d.message = "comparison of pointers to incompatible types";
                        d.span = e->span;
                        curDiagnostics->push_back(std::move(d));
                    } else {
                        // #320: 6.5.8p2, both operands real or both pointers;
                        // 6.5.9p2, both arithmetic, or a pointer and a pointer
                        // or a null pointer constant. A struct/union operand is
                        // neither; a pointer (an array or function converts to
                        // one) compared with a known arithmetic operand is
                        // reported, except an integer one in an equality that
                        // may be a null pointer constant: not a nonzero
                        // constant, and not an expression that reads an
                        // object (`p == x`, 6.5.9p2). At the operator.
                        auto ptrish = [](const std::shared_ptr<TypeNode> &t) {
                            return tcIsPointer(t) || tcIsArray(t) || tcIsFunction(t);
                        };
                        auto arith = [](const std::shared_ptr<TypeNode> &t) {
                            return tcIsKnownScalar(t) && !tcIsPointer(t);
                        };
                        auto notNullConstant = [this](const ExprPtr &x, const std::shared_ptr<TypeNode> &t) {
                            if (tcIsKnownFloating(t)) return true;
                            if (!x) return false;
                            auto v = evalIceInScope(x);
                            if (!v.has_value()) return readsObjectValue(x);
                            return *v != 0;
                        };
                        const bool relational = op != "==" && op != "!=";
                        bool bad = tcIsStructOrUnion(lhs.type) || tcIsStructOrUnion(rhs.type);
                        if (!bad && ptrish(lhs.type) && arith(rhs.type))
                            bad = relational || notNullConstant(be->rhs, rhs.type);
                        if (!bad && arith(lhs.type) && ptrish(rhs.type))
                            bad = relational || notNullConstant(be->lhs, lhs.type);
                        if (bad && reportedOnce_.insert(e.get()).second) {
                            Diagnostic d; d.severity = Diagnostic::Severity::Error;
                            d.message = "invalid operands to binary '" + op + "'";
                            d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                            curDiagnostics->push_back(std::move(d));
                        }
                    }
                }
                auto tn = std::make_shared<TypeNode>();
                tn->kind = TypeNode::Kind::Builtin;
                tn->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                res.type = tn;
                break;
            }
            // Comma operator: type/value of the right operand.
            if (op == ",") {
                res.type = rhs.type;
                res.isLvalue = rhs.isLvalue;
                res.isConst = rhs.isConst;
                break;
            }
            // #320: 6.5.5p2 (* /): each operand shall have arithmetic type; a
            // pointer, array or struct/union one is reported at the operator.
            auto knownNonArith = [](std::shared_ptr<TypeNode> t) {
                while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
                return tcIsPointer(t) || tcIsStructOrUnion(t) || tcIsArray(t);
            };
            if (curDiagnostics && (op == "*" || op == "/")
                && (knownNonArith(lhs.type) || knownNonArith(rhs.type))
                && reportedOnce_.insert(e.get()).second) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "operands of '" + op + "' must have arithmetic type";
                d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                curDiagnostics->push_back(std::move(d));
            }
            // #317: 6.5.5p2 (%), 6.5.7p2 (<< >>), 6.5.10p2, 6.5.11p2,
            // 6.5.12p2 (& ^ |): each operand shall have integer type.
            if (curDiagnostics && (op == "%" || op == "<<" || op == ">>" || op == "&"
                                   || op == "|" || op == "^")
                && (tcIsKnownNonInteger(lhs.type) || tcIsKnownNonInteger(rhs.type))
                && reportedOnce_.insert(e.get()).second) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "operands of '" + op + "' must have integer type";
                d.span = be->opSpan.begin.line > 0 ? be->opSpan : e->span;
                curDiagnostics->push_back(std::move(d));
            }
            // Remaining arithmetic/bitwise/shift operators: best-effort type.
            res.type = lhs.type ? lhs.type : rhs.type;
            break;
        }
        case Expr::Kind::Sizeof: {
            auto so = std::dynamic_pointer_cast<SizeofExpr>(e);
            if (!so) break;
            // sizeof yields size_t; we report it as an (unsigned long) builtin.
            auto resultTy = std::make_shared<TypeNode>();
            resultTy->kind = TypeNode::Kind::Builtin;
            resultTy->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Unsigned);
            resultTy->simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Long);
            res.type = resultTy;

            // sizeof(type-name) form: check the operand type for completeness.
            if (so->typeSpecs.has_value()) {
                if (functionDepth > 0) bindTypedefNames(*so->typeSpecs);   // #295
                // Build the operand type from the recorded specifiers (no
                // declarator: this is the bare `sizeof(T)` type-name form).
                auto opType = canonicalTypeRepr(*so->typeSpecs, nullptr);
                if (!opType) opType = buildTypeFromDeclaration(*so->typeSpecs, nullptr, false, nullptr);
                if (curDiagnostics && tcIsVoid(opType)) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid application of 'sizeof' to an incomplete type 'void'";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && tcIsKnownIncomplete(opType, structUnionTagDefs)
                           && reportedOnce_.insert(e.get()).second) {
                    // #320: 6.5.3.4p1, nor to the name of a struct/union type
                    // that is never completed.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid application of 'sizeof' to an incomplete type '"
                        + tcTagName(opType) + "'";
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                }
                break;
            }
            // #301: a type name with a declarator (`sizeof(T[2])`): its
            // typedef-name is resolved while its scope is open, as a cast's
            // is (#253), so the operand has the type the typedef denotes.
            if (so->type && *so->type) {
                so->type = resolveTypeNameTypedefs(*so->type);
                break;
            }
            // sizeof expression form: the operand is an unevaluated expression.
            if (so->expr) {
                ExprTypeResult opRes = typeOfExpr(so->expr);
                // C 6.5.3.4p1: sizeof shall not be applied to a function type.
                if (curDiagnostics && (opRes.isFunctionDesignator || tcIsFunction(opRes.type))) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid application of 'sizeof' to a function type";
                    d.span = so->expr->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && tcIsVoid(opRes.type)) {
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid application of 'sizeof' to an incomplete type 'void'";
                    d.span = so->expr->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && opRes.isBitfield && reportedOnce_.insert(e.get()).second) {
                    // #320 A24: 6.5.3.4p1, nor to a bit-field member.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid application of 'sizeof' to a bit-field";
                    d.span = so->expr->span;
                    curDiagnostics->push_back(std::move(d));
                } else if (curDiagnostics && tcIsKnownIncomplete(opRes.type, structUnionTagDefs)
                           && reportedOnce_.insert(e.get()).second) {
                    // #320: 6.5.3.4p1, nor to an expression of a struct/union
                    // type that is never completed.
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = "invalid application of 'sizeof' to an incomplete type '"
                        + tcTagName(opRes.type) + "'";
                    d.span = so->expr->span;
                    curDiagnostics->push_back(std::move(d));
                }
            }
            break;
        }
        case Expr::Kind::AlignOf: {
            // #295: bind a block-scope typedef-name in `_Alignof(T)` while its
            // scope is open; the result type is left empty, as before.
            auto ao = std::dynamic_pointer_cast<AlignOfExpr>(e);
            if (ao && ao->typeSpecs.has_value() && functionDepth > 0) bindTypedefNames(*ao->typeSpecs);
            // #324 (G1): 6.5.3.4p1, _Alignof shall not be applied to a
            // function type or an incomplete type. The type is the built one
            // for a pointer/array form, else the specifiers through the
            // abstract declarator (a function layer, `int(void)`).
            if (ao && ao->typeName && curDiagnostics && reportedOnce_.count(e.get()) == 0) {
                TypeNodePtr opType;
                if (ao->type && !(ao->type->kind == TypeNode::Kind::Builtin && ao->type->text == "type"))
                    opType = resolveTypeNameTypedefs(ao->type);
                else
                    opType = canonicalTypeRepr(ao->typeName->specs, ao->typeName->absDecl);
                while (opType && opType->kind == TypeNode::Kind::Qualified && opType->pointee)
                    opType = opType->pointee;
                std::string msg;
                if (tcIsFunction(opType)) {
                    msg = "invalid application of '_Alignof' to a function type";
                } else if (tcIsKnownIncomplete(opType, structUnionTagDefs)) {
                    msg = "invalid application of '_Alignof' to an incomplete type '" + tcTagName(opType) + "'";
                } else if (opType && opType->kind == TypeNode::Kind::Array && !opType->sizeExpr.has_value()
                           && !opType->arrayIsStar) {
                    msg = "invalid application of '_Alignof' to an incomplete type '"
                        + tcSpellType(opType) + "'";
                }
                if (!msg.empty()) {
                    reportedOnce_.insert(e.get());
                    Diagnostic d; d.severity = Diagnostic::Severity::Error;
                    d.message = msg;
                    d.span = e->span;
                    curDiagnostics->push_back(std::move(d));
                }
            }
            break;
        }
        default: {
            // For other expression kinds, leave type empty for now.
            break;
        }
    }
    return res;
}

void Semantic::checkFunction(const FunctionDefPtr &f, std::vector<wvmcc::Diagnostic> &diagnostics) {
    if (!f) return;
    if (!f->declarator) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "function without declarator";
        diag.span = f->span;
        diagnostics.push_back(std::move(diag));
        return;
    }
    std::string name = declaratorName(f->declarator);
    if (name.empty()) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "function with empty name";
        diag.span = f->declarator->span;
        diagnostics.push_back(std::move(diag));
    }

    // Track internal (static) function definitions for duplicate checking.
    // Use declaratorName(): a function definition's declarator is a
    // Function-kind node whose identifier is nested, so `id.name` directly is
    // empty here (which used to file every static def under "").
    if (f->specifiers.hasStorage(wvmcc::parser::StorageClass::Static)) {
        const std::string &nm = name;
        auto it = internalDefs.find(nm);
        if (it != internalDefs.end() && it->second.second) {
            // duplicate internal definition handled by parser (constraint checks). Do not emit here.
        }
        internalDefs[nm] = std::make_pair(f->span, true);
    }

    // #321 (A31): 6.7.2p2, as for a declaration: `f(void) { ... }` has no
    // type specifier.
    if (f->specifiers.typeSpecifiers.empty()) {
        Diagnostic diag;
        diag.severity = Diagnostic::Severity::Error;
        diag.message = "type specifier missing in declaration (no implicit int in C17)";
        diag.span = f->declarator->span;
        diagnostics.push_back(std::move(diag));
    }
    // #321 (A36, A37): parameter storage classes and `void` (6.7.6.3p2, p10),
    // here and in the parameters' own function declarators.
    checkFunctionDeclarators(f->declarator, /*definition=*/true, diagnostics);

    // Basic parameter checks (presence / empty identifier)
    for (const auto &p : f->params) {
        if (p.declarator && p.declarator->id.name.empty()) {
            if (verbose_) {
                Diagnostic diag;
                diag.severity = Diagnostic::Severity::Warning;
                diag.message = "parameter with empty identifier in function";
                diag.span = p.declarator->span;
                diagnostics.push_back(std::move(diag));
            }
        }
    }

    // If this is a function with a body, we also need to check block-scope
    // declarations (these are handled during traversal via onDeclaration and
    // functionDepth tracking).
}

// #317 (from FunctionCodegen's #297 scan): 6.8.6.1p1 and 6.8.4.2p2 forbid a
// goto, or a switch through a case or default label, from entering the scope
// of an identifier with a variably modified type. Run once the whole body is
// known, since a goto may precede its label. The declarations in scope are
// kept on a stack; a jump enters a scope when some declaration in scope at the
// target is not in scope, as the same declaration, at the jump.
void Semantic::checkJumpsIntoVmScope(const FunctionDefPtr &f) {
    if (!f || !curDiagnostics) return;
    using VmStack = std::vector<const Declaration *>;
    struct Jump { const Stmt *node; VmStack atJump; VmStack atLabel; };
    VmStack vm;
    std::unordered_map<std::string, VmStack> vmAtLabel;
    std::vector<Jump> jumps;             // in source order
    std::vector<VmStack> switchStack;    // vm stack at each enclosing switch
    auto declare = [&](const Declaration &d) {
        if (d.declarator && ConstExprEvaluator::isVmType(canonicalTypeRepr(d.specifiers, d.declarator)))
            vm.push_back(&d);
    };
    std::function<void(const StmtPtr &)> stmt;
    auto items = [&](const std::vector<BlockItemPtr> &list) {
        const size_t mark = vm.size();
        for (const auto &bi : list) {
            if (!bi) continue;
            if (auto dp = std::get_if<DeclarationPtr>(&bi->item)) { if (*dp) declare(**dp); }
            else if (auto sp = std::get_if<StmtPtr>(&bi->item)) stmt(*sp);
        }
        vm.resize(mark);
    };
    stmt = [&](const StmtPtr &s) {
        if (!s) return;
        using K = Stmt::Kind;
        switch (s->kind) {
        case K::Compound: items(static_cast<const CompoundStmt &>(*s).items); return;
        case K::Label: {
            const auto &ls = static_cast<const LabelStmt &>(*s);
            vmAtLabel[ls.name] = vm;
            stmt(ls.stmt);
            return;
        }
        case K::Goto: jumps.push_back({s.get(), vm, {}}); return;
        case K::If: {
            const auto &i = static_cast<const IfStmt &>(*s);
            stmt(i.thenStmt);
            if (i.elseStmt) stmt(*i.elseStmt);
            return;
        }
        case K::While:   stmt(static_cast<const WhileStmt &>(*s).body); return;
        case K::DoWhile: stmt(static_cast<const DoWhileStmt &>(*s).body); return;
        case K::For: {
            // Clause-1 declarations are in scope in the body (6.8.5p5).
            const auto &fs = static_cast<const ForStmt &>(*s);
            const size_t mark = vm.size();
            for (const auto &bi : fs.init)
                if (bi)
                    if (auto dp = std::get_if<DeclarationPtr>(&bi->item))
                        if (*dp) declare(**dp);
            stmt(fs.body);
            vm.resize(mark);
            return;
        }
        case K::Switch:
            switchStack.push_back(vm);
            stmt(static_cast<const SwitchStmt &>(*s).body);
            switchStack.pop_back();
            return;
        case K::Case:
            if (!switchStack.empty()) jumps.push_back({s.get(), switchStack.back(), vm});
            stmt(static_cast<const CaseStmt &>(*s).stmt);
            return;
        case K::Default:
            if (!switchStack.empty()) jumps.push_back({s.get(), switchStack.back(), vm});
            stmt(static_cast<const DefaultStmt &>(*s).stmt);
            return;
        default: return;
        }
    };
    items(f->body);

    auto contains = [](const VmStack &atJump, const VmStack &atTarget) {
        return atTarget.size() <= atJump.size()
            && std::equal(atTarget.begin(), atTarget.end(), atJump.begin());
    };
    for (const auto &j : jumps) {
        Diagnostic d;
        d.severity = Diagnostic::Severity::Error;
        if (j.node->kind == Stmt::Kind::Goto) {
            const auto &g = static_cast<const GotoStmt &>(*j.node);
            auto it = vmAtLabel.find(g.label);
            if (it == vmAtLabel.end()) continue;   // undeclared: the parser errored
            if (contains(j.atJump, it->second)) continue;
            d.message = "jump into scope of identifier with variably modified type";
            d.span = g.span;
        } else {
            if (contains(j.atJump, j.atLabel)) continue;
            d.message = "switch jumps into scope of identifier with variably modified type";
            d.span = j.node->kind == Stmt::Kind::Case
                ? static_cast<const CaseStmt &>(*j.node).keywordSpan
                : static_cast<const DefaultStmt &>(*j.node).keywordSpan;
        }
        curDiagnostics->push_back(std::move(d));
    }
}

// #317 (from FunctionCodegen's collectSwitchSegments): 6.8.4.2p3. Each case
// label's expression shall be an integer constant expression, no two of them
// may have the same value after conversion to the promoted type of the
// controlling expression (p5, #178), and there is at most one default label.
// A nested switch has its own labels, so it is not entered. The value is
// computed as codegen computes it: a `sizeof expr` in a label has the value
// onStmt stored for it (#322), so codegen gets the same one. The duplicate
// check runs only when the controlling expression's type is known for certain
// to be an integer type; codegen keeps its own duplicate check for the rest.
// How a case value converts: 64-bit keeps it, unsigned int keeps the low 32
// bits zero-extended, any other integer type promotes to int and keeps them
// sign-extended. Unknown: no duplicate check.
Semantic::SwitchConv Semantic::switchConversion(const SwitchStmt &sw) const {
    using Conv = SwitchConv;
    auto ct = sw.cond ? typeOfExpr(sw.cond).type : nullptr;
    while (ct && ct->kind == TypeNode::Kind::Qualified && ct->pointee) ct = ct->pointee;
    if (ct && ct->kind == TypeNode::Kind::Enum) return Conv::I32;
    const int k = tcArithKind(ct);
    if (k == 1 || (k >= 4 && k <= 6) || k == 12 || k == 13 || k == 14) return Conv::I32;
    if (k == 15) return Conv::U32;
    if (k >= 16 && k <= 19) return Conv::Wide;
    return Conv::Unknown;
}

void Semantic::checkSwitchLabels(const SwitchStmt &sw, SwitchConv conv) {
    if (!curDiagnostics) return;
    using Conv = SwitchConv;
    auto convert = [&](long long v) -> long long {
        if (conv == Conv::Wide) return v;
        if (conv == Conv::U32) return (long long)(uint32_t)(uint64_t)v;
        return (long long)(int32_t)(uint32_t)(uint64_t)v;
    };
    std::unordered_set<long long> values;
    bool sawDefault = false;
    std::function<void(const StmtPtr &)> walk = [&](const StmtPtr &s) {
        if (!s) return;
        using K = Stmt::Kind;
        switch (s->kind) {
        case K::Switch: return;   // its labels are its own
        case K::Case: {
            const auto &cs = static_cast<const CaseStmt &>(*s);
            auto v = ConstExprEvaluator::evalIntegerConstantExpr(cs.value);
            if (!v.has_value()) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "case label requires an integer constant expression";
                if (cs.value) d.span = cs.value->span;
                curDiagnostics->push_back(std::move(d));
            } else if (conv != Conv::Unknown && !values.insert(convert(*v)).second) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "duplicate case value " + std::to_string(convert(*v)) + " in switch";
                d.span = cs.span;
                curDiagnostics->push_back(std::move(d));
            }
            walk(cs.stmt);
            return;
        }
        case K::Default: {
            const auto &ds = static_cast<const DefaultStmt &>(*s);
            if (sawDefault) {
                Diagnostic d; d.severity = Diagnostic::Severity::Error;
                d.message = "more than one 'default' label in a switch";
                d.span = ds.keywordSpan;
                curDiagnostics->push_back(std::move(d));
            }
            sawDefault = true;
            walk(ds.stmt);
            return;
        }
        case K::Compound:
            for (const auto &bi : static_cast<const CompoundStmt &>(*s).items)
                if (bi)
                    if (auto sp = std::get_if<StmtPtr>(&bi->item)) walk(*sp);
            return;
        case K::Label:   walk(static_cast<const LabelStmt &>(*s).stmt); return;
        case K::If: {
            const auto &i = static_cast<const IfStmt &>(*s);
            walk(i.thenStmt);
            if (i.elseStmt) walk(*i.elseStmt);
            return;
        }
        case K::While:   walk(static_cast<const WhileStmt &>(*s).body); return;
        case K::DoWhile: walk(static_cast<const DoWhileStmt &>(*s).body); return;
        case K::For:     walk(static_cast<const ForStmt &>(*s).body); return;
        default: return;
        }
    };
    walk(sw.body);
}

// #317 group B: what codegen rejected in calls to the wvmcc builtins, and in
// the variadic arguments of a call, checked here before the AST passes. The
// messages are codegen's; codegen keeps each check as "internal error: …".
void Semantic::checkCall(const std::shared_ptr<CallExpr> &c, const std::shared_ptr<TypeNode> &fnType,
                         const std::vector<ExprTypeResult> &argTypes) const {
    if (!c || !curDiagnostics) return;
    auto report = [&](const ExprPtr &at, const std::string &message) {
        if (!at || !reportedOnce_.insert(at.get()).second) return;
        Diagnostic d; d.severity = Diagnostic::Severity::Error;
        d.message = message;
        d.span = at->span;
        curDiagnostics->push_back(std::move(d));
    };
    const ExprPtr self = std::static_pointer_cast<Expr>(c);
    std::string name;
    if (c->callee && c->callee->kind == Expr::Kind::Ident)
        name = std::static_pointer_cast<IdentifierExpr>(c->callee)->name;

    if (name == "__builtin_va_start") {
        if (c->args.empty()) return;
        if (!curFnVariadic_) { report(self, "__builtin_va_start used outside a variadic function"); return; }
        checkVaListLocal(c->args[0]);
        return;
    }
    if (name == "__builtin_va_copy") {
        if (c->args.size() >= 2) checkVaListLocal(c->args[0]);
        return;
    }
    if (name == setjmpsites::kSetjmpBuiltin) {
        tuCallsSetjmp_ = true;   // #323
        if (c->args.size() != 1) { report(self, "setjmp expects one argument"); return; }
        if (freestanding_) {
            // The tag lives in libc's setjmp.c, which -ffreestanding does not link.
            report(self, "setjmp needs the hosted runtime; it is not available with -ffreestanding");
            return;
        }
        if (!curSetjmpSites_.siteOfCall.count(c.get()))
            report(self, "setjmp cannot be used here: C17 7.13.1.1p4 allows it only as the "
                         "entire controlling expression of an if, switch, while, do or for "
                         "statement, as one operand of ==, !=, <, >, <= or >= with an integer "
                         "constant expression, or as the operand of !, the result being that "
                         "entire controlling expression, or as the entire expression of an "
                         "expression statement (possibly cast to void); anywhere else, such "
                         "as `int r = setjmp(env);` or `r = setjmp(env);`, the behavior is "
                         "undefined (p5). Write, for example, `if (setjmp(env) == 0)` or "
                         "`switch (setjmp(env))`");
        return;
    }
    if (name == "__builtin_wvmcc_longjmp") {
        // #323: the throwing half of longjmp (#133); its payload is (jmp_buf, int).
        if (c->args.size() != 2) report(self, "__builtin_wvmcc_longjmp expects (jmp_buf, int)");
        else longjmpCalls_.push_back(self);
        return;
    }
    if (name == "__builtin_wvmcc_memory_size" || name == "__builtin_wvmcc_memory_grow") {
        // #162: the memory index selects a Wasm memory, so it is a constant.
        const bool isGrow = name == "__builtin_wvmcc_memory_grow";
        if (c->args.size() != (isGrow ? 2u : 1u)) {
            report(self, name + (isGrow ? " expects (memory index, page count)" : " expects (memory index)"));
            return;
        }
        // #322: an enumeration constant the parser left as a name (a
        // file-scope one, unless a local declaration hides it) has its
        // value; the value is stored for code generation.
        ConstExprEvaluator::ValueResolverScope enumValues(
            [this](const ExprPtr &e) -> std::optional<long long> {
                if (!e || e->kind != Expr::Kind::Ident) return std::nullopt;
                const auto &n = std::static_pointer_cast<IdentifierExpr>(e)->name;
                if (!enumeratorNames_.count(n) || lookupLocal(n)) return std::nullopt;
                auto it = fileScopeEnumValues_.find(n);
                if (it == fileScopeEnumValues_.end()) return std::nullopt;
                return it->second;
            });
        auto n = ConstExprEvaluator::evalIntegerConstantExpr(c->args[0]);
        c->memoryIndex = n;
        if (!n) report(self, "the memory index of " + name + " must be an integer constant expression");
        else if (*n < 0 || *n > 14)
            report(self, name + ": memory index " + std::to_string(*n) + " is out of range (0..14)");
        else if (isGrow && *n == 1)
            report(self, name + ": mem[1] is the shadow stack, which cannot be grown");
        return;
    }
    // Variadic arguments are passed in 8-byte slots; a struct or union does not
    // fit one, and wvmcc does not pass it another way.
    if (fnType && fnType->isVariadic) {
        for (size_t i = fnType->params.size(); i < c->args.size() && i < argTypes.size(); ++i) {
            auto t = argTypes[i].type;
            while (t && t->kind == TypeNode::Kind::Qualified && t->pointee) t = t->pointee;
            if (t && (t->kind == TypeNode::Kind::Struct || t->kind == TypeNode::Kind::Union))
                report(c->args[i], "variadic struct-by-value arguments not yet supported");
        }
    }
}

// #317 (from codegen's assignTopToApLocal): wvmcc's va_list ABI keeps the
// va_list in a Wasm local, so it must be named by an identifier that codegen
// gives one: a parameter or an automatic block-scope object, not of struct,
// union or array type, whose address is not taken (AddressTakenAnalyzer, as
// codegen runs it).
void Semantic::checkVaListLocal(const ExprPtr &ap) const {
    bool ok = false;
    if (ap && ap->kind == Expr::Kind::Ident) {
        const auto &nm = std::static_pointer_cast<IdentifierExpr>(ap)->name;
        if (const LocalSym *sym = lookupLocal(nm)) {
            const bool aggregate = sym->type
                && (tcIsStructOrUnion(sym->type) || tcIsArray(sym->type));
            const bool taken = curAddressTaken_.unresolvedNames.count(nm) > 0
                || (sym->paramIndex >= 0 && curAddressTaken_.params.count((size_t)sym->paramIndex) > 0)
                || (sym->decl && curAddressTaken_.decls.count(sym->decl) > 0);
            const bool automatic = sym->paramIndex >= 0
                || (sym->decl && !sym->staticStorage && !sym->threadLocal);
            ok = automatic && !aggregate && !taken;
        }
    }
    if (!ok && ap && curDiagnostics && reportedOnce_.insert(ap.get()).second) {
        Diagnostic d; d.severity = Diagnostic::Severity::Error;
        d.message = "va_list argument must be a plain local variable";
        d.span = ap->span;
        curDiagnostics->push_back(std::move(d));
    }
}

// #317 (from codegen's #207 check): run the brace-elision rewrite on a copy and
// report each clause that starts the elided initializer of a member or element
// with no scalar member, where codegen's initializer walk would find nothing
// to give the value to.
void Semantic::checkEmptyAggregateInit(const std::shared_ptr<TypeNode> &type,
                                       const InitializerPtr &init) const {
    if (!type || !init || init->kind != Initializer::Kind::List || !curDiagnostics) return;
    std::vector<wvmcc::SourceSpan> found;
    g_noLeafClauses = &found;
    normalizeBraceElision(type, cloneInitializer(init), *this);
    g_noLeafClauses = nullptr;
    for (const auto &span : found) {
        Diagnostic d; d.severity = Diagnostic::Severity::Error;
        d.message = "initializer for aggregate with no elements requires explicit braces";
        d.span = span;
        curDiagnostics->push_back(std::move(d));
    }
}

} // namespace wvmcc::parser
