#include "AstQueries.hpp"

#include "../parser/SetjmpSites.hpp"
#include "../parser/ASTVisitor.hpp"

namespace wvmcc::opt {

using namespace wvmcc::parser;

namespace {

// Labels and the `case` / `default` labels of switches enclosing the walk's
// root. `switchDepth` counts the switches entered below the root; a `case` or
// `default` seen at depth 0 belongs to a switch outside the subtree.
bool hasLabelEntry(const StmtPtr &s, int switchDepth);

bool itemsHaveLabelEntry(const std::vector<BlockItemPtr> &items, int switchDepth) {
    for (const auto &bi : items) {
        if (!bi) continue;
        if (auto *st = std::get_if<StmtPtr>(&bi->item))
            if (hasLabelEntry(*st, switchDepth)) return true;
    }
    return false;
}

bool hasLabelEntry(const StmtPtr &s, int switchDepth) {
    if (!s) return false;
    using K = Stmt::Kind;
    switch (s->kind) {
    case K::Label:
        return true;
    case K::Case:
        if (switchDepth == 0) return true;
        return hasLabelEntry(static_cast<const CaseStmt &>(*s).stmt, switchDepth);
    case K::Default:
        if (switchDepth == 0) return true;
        return hasLabelEntry(static_cast<const DefaultStmt &>(*s).stmt, switchDepth);
    case K::Switch:
        return hasLabelEntry(static_cast<const SwitchStmt &>(*s).body, switchDepth + 1);
    case K::Compound:
        return itemsHaveLabelEntry(static_cast<const CompoundStmt &>(*s).items, switchDepth);
    case K::If: {
        const auto &i = static_cast<const IfStmt &>(*s);
        return hasLabelEntry(i.thenStmt, switchDepth)
            || (i.elseStmt && hasLabelEntry(*i.elseStmt, switchDepth));
    }
    case K::While:
        return hasLabelEntry(static_cast<const WhileStmt &>(*s).body, switchDepth);
    case K::DoWhile:
        return hasLabelEntry(static_cast<const DoWhileStmt &>(*s).body, switchDepth);
    case K::For: {
        const auto &f = static_cast<const ForStmt &>(*s);
        return itemsHaveLabelEntry(f.init, switchDepth) || hasLabelEntry(f.body, switchDepth);
    }
    case K::Expr:
    case K::Return:
    case K::Break:
    case K::Continue:
    case K::Goto:
    case K::Empty:
        return false;
    }
    return false;
}

// Finds a call to the setjmp builtin anywhere in a statement, including the
// initializers of declarations inside it.
struct SetjmpFinder : ASTVisitor {
    bool found = false;
    void onCall(const std::shared_ptr<CallExpr> &call) override {
        if (!call->callee || call->callee->kind != Expr::Kind::Ident) return;
        if (static_cast<const IdentifierExpr &>(*call->callee).name
            == parser::setjmpsites::kSetjmpBuiltin)
            found = true;
    }
};

} // namespace

bool hasInteriorEntry(const StmtPtr &s) {
    if (!s) return false;
    if (hasLabelEntry(s, 0)) return true;
    SetjmpFinder f;
    f.traverseStmt(s);
    return f.found;
}

} // namespace wvmcc::opt
