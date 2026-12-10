// #133: find the setjmp calls in a function and give each one a label.
#pragma once

#include "AST.hpp"
#include "ConstExprEval.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace wvmcc::parser::setjmpsites {

// The name codegen recognises. <setjmp.h> defines the setjmp macro as a call
// to it, because a call that returns twice cannot be a function.
inline constexpr const char* kSetjmpBuiltin = "__builtin_setjmp";

// The label naming setjmp site `site`. Synthetic, so it cannot collide with a
// C label: '$' is not an identifier character.
inline std::string labelForSite(int site) {
    return "__wvmcc_setjmp$" + std::to_string(site);
}

// What markSetjmpSites found.
struct Sites {
    // Label names in source order; a site's id is its index here.
    std::vector<std::string> labels;
    // The setjmp call node each site came from. Emission looks a call up here
    // rather than counting, so a setjmp in a context that could not be labelled
    // is recognised as such instead of silently taking another site's id.
    std::unordered_map<const wvmcc::parser::CallExpr*, int> siteOfCall;
};

namespace detail {

// Does this expression contain a call to the setjmp builtin?
inline bool exprHasSetjmp(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    if (!e) return false;
    switch (e->kind) {
    case K::Call: {
        const auto& c = static_cast<const wvmcc::parser::CallExpr&>(*e);
        if (c.callee && c.callee->kind == K::Ident &&
            static_cast<const wvmcc::parser::IdentifierExpr&>(*c.callee).name ==
                kSetjmpBuiltin) {
            return true;
        }
        if (exprHasSetjmp(c.callee)) return true;
        for (const auto& a : c.args) if (exprHasSetjmp(a)) return true;
        return false;
    }
    case K::Unary:
        return exprHasSetjmp(static_cast<const wvmcc::parser::UnaryExpr&>(*e).rhs);
    case K::PostfixUnary:
        return exprHasSetjmp(
            static_cast<const wvmcc::parser::PostfixUnaryExpr&>(*e).base);
    case K::Binary: {
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*e);
        return exprHasSetjmp(b.lhs) || exprHasSetjmp(b.rhs);
    }
    case K::Ternary: {
        const auto& t = static_cast<const wvmcc::parser::TernaryExpr&>(*e);
        return exprHasSetjmp(t.cond) || exprHasSetjmp(t.thenExpr) ||
               exprHasSetjmp(t.elseExpr);
    }
    case K::Cast:
        return exprHasSetjmp(static_cast<const wvmcc::parser::CastExpr&>(*e).expr);
    case K::Member:
        return exprHasSetjmp(static_cast<const wvmcc::parser::MemberExpr&>(*e).base);
    case K::Index: {
        const auto& i = static_cast<const wvmcc::parser::IndexExpr&>(*e);
        return exprHasSetjmp(i.base) || exprHasSetjmp(i.index);
    }
    default:
        // Identifiers, literals, sizeof/_Alignof (unevaluated), compound
        // literals and _Generic cannot carry an evaluated setjmp call in any
        // form 7.13.1.1p4 permits.
        return false;
    }
}

// Is `e` a call to the setjmp builtin?
inline const wvmcc::parser::CallExpr* asSetjmpCall(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    if (!e || e->kind != K::Call) return nullptr;
    const auto& c = static_cast<const wvmcc::parser::CallExpr&>(*e);
    if (c.callee && c.callee->kind == K::Ident &&
        static_cast<const wvmcc::parser::IdentifierExpr&>(*c.callee).name == kSetjmpBuiltin)
        return &c;
    return nullptr;
}

// The setjmp call a controlling expression may hold under 7.13.1.1p4: the
// whole expression, one operand of a relational or equality operator whose
// other operand is an integer constant expression, or the operand of `!`.
inline const wvmcc::parser::CallExpr* permittedInControl(const wvmcc::parser::ExprPtr& e) {
    using K = wvmcc::parser::Expr::Kind;
    if (auto c = asSetjmpCall(e)) return c;
    if (!e) return nullptr;
    if (e->kind == K::Unary) {
        const auto& u = static_cast<const wvmcc::parser::UnaryExpr&>(*e);
        return u.op == "!" ? asSetjmpCall(u.rhs) : nullptr;
    }
    if (e->kind == K::Binary) {
        const auto& b = static_cast<const wvmcc::parser::BinaryExpr&>(*e);
        if (b.op != "<" && b.op != ">" && b.op != "<=" && b.op != ">=" &&
            b.op != "==" && b.op != "!=")
            return nullptr;
        using wvmcc::parser::ConstExprEvaluator;
        if (auto c = asSetjmpCall(b.lhs))
            return ConstExprEvaluator::isIntegerConstantExpr(b.rhs) ? c : nullptr;
        if (auto c = asSetjmpCall(b.rhs))
            return ConstExprEvaluator::isIntegerConstantExpr(b.lhs) ? c : nullptr;
    }
    return nullptr;
}

// Is `t` the type void (possibly qualified)?
inline bool isVoidType(wvmcc::parser::TypeNodePtr t) {
    while (t && t->kind == wvmcc::parser::TypeNode::Kind::Qualified) t = t->pointee;
    return t && t->kind == wvmcc::parser::TypeNode::Kind::Builtin && !t->simple.empty() &&
           t->simple[0] == wvmcc::parser::DeclarationSpecifiers::SimpleTypeSpecifier::Void;
}

// The setjmp call statement `s` holds in a context 7.13.1.1p4 permits: the
// controlling expression of if, switch, while, do or for in one of the shapes
// above, or the entire expression of an expression statement (possibly cast
// to void). Null otherwise; any other context is undefined (p5), so a setjmp
// there gets no site and is rejected at emission.
inline const wvmcc::parser::CallExpr* permittedSetjmpCall(const wvmcc::parser::StmtPtr& s) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return nullptr;
    switch (s->kind) {
    case K::Expr: {
        auto e = static_cast<const wvmcc::parser::ExprStmt&>(*s).expr;
        if (e && e->kind == wvmcc::parser::Expr::Kind::Cast) {
            const auto& c = static_cast<const wvmcc::parser::CastExpr&>(*e);
            if (isVoidType(c.type)) e = c.expr;
        }
        return asSetjmpCall(e);
    }
    case K::If:
        return permittedInControl(static_cast<const wvmcc::parser::IfStmt&>(*s).cond);
    case K::While:
        return permittedInControl(static_cast<const wvmcc::parser::WhileStmt&>(*s).cond);
    case K::DoWhile:
        return permittedInControl(static_cast<const wvmcc::parser::DoWhileStmt&>(*s).cond);
    case K::Switch:
        return permittedInControl(static_cast<const wvmcc::parser::SwitchStmt&>(*s).cond);
    case K::For: {
        const auto& f = static_cast<const wvmcc::parser::ForStmt&>(*s);
        return f.cond ? permittedInControl(*f.cond) : nullptr;
    }
    default:
        return nullptr;
    }
}

// Does this statement evaluate a setjmp call in one of its OWN expressions —
// its controlling expression, or the expression it is? Not its sub-statements:
// those own their own calls.
inline bool stmtOwnsSetjmp(const wvmcc::parser::StmtPtr& s) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return false;
    switch (s->kind) {
    case K::Expr:
        return exprHasSetjmp(static_cast<const wvmcc::parser::ExprStmt&>(*s).expr);
    case K::If:
        return exprHasSetjmp(static_cast<const wvmcc::parser::IfStmt&>(*s).cond);
    case K::While:
        return exprHasSetjmp(static_cast<const wvmcc::parser::WhileStmt&>(*s).cond);
    case K::DoWhile:
        return exprHasSetjmp(static_cast<const wvmcc::parser::DoWhileStmt&>(*s).cond);
    case K::Switch:
        return exprHasSetjmp(static_cast<const wvmcc::parser::SwitchStmt&>(*s).cond);
    case K::Return: {
        const auto& r = static_cast<const wvmcc::parser::ReturnStmt&>(*s);
        return r.value.has_value() && exprHasSetjmp(*r.value);
    }
    case K::For: {
        const auto& f = static_cast<const wvmcc::parser::ForStmt&>(*s);
        return (f.cond.has_value() && exprHasSetjmp(*f.cond)) ||
               (f.step.has_value() && exprHasSetjmp(*f.step));
    }
    default:
        return false;
    }
}

void markStmt(wvmcc::parser::StmtPtr& s, Sites& out, bool rewrite);

inline void markItem(wvmcc::parser::BlockItemPtr& bi, Sites& out, bool rewrite) {
    if (!bi) return;
    if (auto* sp = std::get_if<wvmcc::parser::StmtPtr>(&bi->item)) markStmt(*sp, out, rewrite);
}

// Walk `s`, wrapping every setjmp-owning statement in a synthetic label.
//
// The label is what makes a longjmp expressible: resuming a setjmp means
// re-entering the statement the call sits in, which is exactly a `goto` to a
// label naming that statement — so the existing goto machinery (segmentation,
// entry-target routing into nested scopes, target consumption) carries it with
// no changes. Re-running the statement is right because 7.13.1.1p4 leaves the
// setjmp call as the whole controlling expression (or compared there with a
// constant, or negated), or the whole expression statement, so nothing else in
// it has side effects to repeat, and the call itself yields the longjmp's value
// rather than arming again. The exceptions are `do` and `for` (#199): their
// statement starts with the body or clause-1, not the condition, so codegen
// skips those on a resume (see controlIsSetjmpSite). A statement whose setjmp
// is in any other context is not labelled, and that call is rejected at
// emission. #317: with `rewrite` false the sites are only recorded (labels and
// siteOfCall as with it true) and `s` is left as it is, so Semantic can tell a
// setjmp outside these contexts from the same walk codegen labels with.
inline void markStmt(wvmcc::parser::StmtPtr& s, Sites& out, bool rewrite) {
    using K = wvmcc::parser::Stmt::Kind;
    if (!s) return;

    // `inner` is the statement whose children get walked. When this statement
    // owns a setjmp it is wrapped, and `inner` stays the original — descending
    // into the wrapper instead would find the same setjmp again and wrap
    // forever.
    wvmcc::parser::StmtPtr inner = s;
    const auto* permitted = permittedSetjmpCall(s);
    if (permitted) {
        const int site = (int)out.labels.size();
        auto label = std::make_shared<wvmcc::parser::LabelStmt>();
        label->kind = K::Label;
        label->span = s->span;
        label->name = labelForSite(site);
        label->stmt = s;
        out.labels.push_back(label->name);
        out.siteOfCall[permitted] = site;
        if (rewrite) s = label;
    }

    // Descend. Mirrors collectLabels' walk, so the two agree on what a
    // statement's children are.
    switch (inner->kind) {
    case K::Label:
        markStmt(static_cast<wvmcc::parser::LabelStmt&>(*inner).stmt, out, rewrite);
        return;
    case K::Compound:
        for (auto& it : static_cast<wvmcc::parser::CompoundStmt&>(*inner).items)
            markItem(it, out, rewrite);
        return;
    case K::If: {
        auto& i = static_cast<wvmcc::parser::IfStmt&>(*inner);
        markStmt(i.thenStmt, out, rewrite);
        if (i.elseStmt) markStmt(*i.elseStmt, out, rewrite);
        return;
    }
    case K::While:
        markStmt(static_cast<wvmcc::parser::WhileStmt&>(*inner).body, out, rewrite);
        return;
    case K::DoWhile:
        markStmt(static_cast<wvmcc::parser::DoWhileStmt&>(*inner).body, out, rewrite);
        return;
    case K::For: {
        auto& f = static_cast<wvmcc::parser::ForStmt&>(*inner);
        // #204: clause-1 is not walked. It is an expression or a declaration
        // (6.8.5.3), not an expression statement, so it is none of the
        // 7.13.1.1p4 contexts; a setjmp there gets no site and is rejected at
        // emission. It holds no statements, so no other site is missed.
        markStmt(f.body, out, rewrite);
        return;
    }
    case K::Switch:
        markStmt(static_cast<wvmcc::parser::SwitchStmt&>(*inner).body, out, rewrite);
        return;
    case K::Case:
        markStmt(static_cast<wvmcc::parser::CaseStmt&>(*inner).stmt, out, rewrite);
        return;
    case K::Default:
        markStmt(static_cast<wvmcc::parser::DefaultStmt&>(*inner).stmt, out, rewrite);
        return;
    default:
        return;
    }
}

} // namespace detail

// #199: is `cond`, the controlling expression of a loop, a labelled setjmp
// site? A longjmp to such a `do` or `for` must resume at the condition.
inline bool controlIsSetjmpSite(const Sites& sites, const wvmcc::parser::ExprPtr& cond) {
    if (sites.labels.empty()) return false;
    const auto* c = detail::permittedInControl(cond);
    return c && sites.siteOfCall.count(c);
}

// Label every setjmp site in `body`, rewriting it in place. Returns the label
// names in source order; the index of a name is that site's id, which is what
// __builtin_setjmp writes into the jmp_buf and the catch reads back out.
// Empty when the function calls no setjmp, and then `body` is untouched.
inline Sites markSetjmpSites(std::vector<wvmcc::parser::BlockItemPtr>& body) {
    Sites sites;
    for (auto& item : body) detail::markItem(item, sites, /*rewrite=*/true);
    return sites;
}

// #317: the sites markSetjmpSites would label, without rewriting `body`.
inline Sites findSetjmpSites(std::vector<wvmcc::parser::BlockItemPtr>& body) {
    Sites sites;
    for (auto& item : body) detail::markItem(item, sites, /*rewrite=*/false);
    return sites;
}

} // namespace wvmcc::parser::setjmpsites
