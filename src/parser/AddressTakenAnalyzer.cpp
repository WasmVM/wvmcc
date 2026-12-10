#include "AddressTakenAnalyzer.hpp"

namespace wvmcc::parser {

namespace {

// The name a declarator binds, walking inward past pointer/array/function
// layers until an identifier is found. Mirrors FunctionCodegen's own
// declaratorBoundName -- both must agree on which name a declaration
// introduces, or the analyzer would key the result off a name codegen never
// looks up.
std::string boundName(const wvmcc::parser::DeclaratorPtr& d) {
    for (auto cur = d; cur; cur = (cur->inner.has_value() ? *cur->inner : nullptr)) {
        if (!cur->id.name.empty()) return cur->id.name;
    }
    return std::string();
}

} // namespace

AddressTakenResult AddressTakenAnalyzer::analyze(const wvmcc::parser::FunctionDefPtr& funcDef) {
    result_ = AddressTakenResult{};
    scopes_.clear();
    if (!funcDef) return result_;

    // Function scope: the parameters. The body's own block scope nests inside
    // it, so a local shadowing a parameter binds the local.
    pushScope();
    for (std::size_t i = 0; i < funcDef->params.size(); ++i) {
        std::string name = boundName(funcDef->params[i].declarator);
        if (name.empty()) continue;
        Binding b;
        b.decl = nullptr;
        b.paramIndex = i;
        declare(name, b);
    }

    pushScope();
    walkItems(funcDef->body);
    popScope();

    popScope();
    return result_;
}

void AddressTakenAnalyzer::pushScope() {
    scopes_.emplace_back();
}

void AddressTakenAnalyzer::popScope() {
    if (!scopes_.empty()) scopes_.pop_back();
}

void AddressTakenAnalyzer::declare(const std::string& name, Binding binding) {
    if (name.empty() || scopes_.empty()) return;
    scopes_.back()[name] = binding;
}

void AddressTakenAnalyzer::markAddressTaken(const std::string& name) {
    if (name.empty()) return;
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto found = it->find(name);
        if (found == it->end()) continue;
        if (found->second.decl) result_.decls.insert(found->second.decl);
        else result_.params.insert(found->second.paramIndex);
        return;
    }
    // Not a local or a parameter: a file-scope object, a function name, or
    // something this walker does not model. Fall back to the name so the
    // consumer over-approximates rather than missing a spill.
    result_.unresolvedNames.insert(name);
}

void AddressTakenAnalyzer::walkItems(const std::vector<wvmcc::parser::BlockItemPtr>& items) {
    for (const auto& item : items) walkItem(item);
}

void AddressTakenAnalyzer::walkItem(const wvmcc::parser::BlockItemPtr& item) {
    if (!item) return;

    std::visit([&](const auto& variantItem) {
        using T = std::decay_t<decltype(variantItem)>;
        if constexpr (std::is_same_v<T, wvmcc::parser::DeclarationPtr>) {
            if (!variantItem) return;
            // 6.2.1p7: the scope of an identifier begins just after its
            // declarator, so the name is visible in its own initializer
            // (`void *p = &p;`). Declare first, then walk.
            Binding b;
            b.decl = variantItem.get();
            declare(boundName(variantItem->declarator), b);
            if (variantItem->initializer) walkInitializer(*variantItem->initializer);
        } else if constexpr (std::is_same_v<T, wvmcc::parser::StmtPtr>) {
            walkStmt(variantItem);
        }
        // _Static_assert holds a constant expression: nothing is evaluated,
        // so no address is taken at run time.
    }, item->item);
}

void AddressTakenAnalyzer::walkStmt(const wvmcc::parser::StmtPtr& stmt) {
    if (!stmt) return;

    using K = wvmcc::parser::Stmt::Kind;
    switch (stmt->kind) {
    case K::Compound: {
        const auto& s = static_cast<const wvmcc::parser::CompoundStmt&>(*stmt);
        pushScope();
        walkItems(s.items);
        popScope();
        break;
    }
    case K::Expr: {
        const auto& s = static_cast<const wvmcc::parser::ExprStmt&>(*stmt);
        walkExpr(s.expr);
        break;
    }
    case K::Return: {
        const auto& s = static_cast<const wvmcc::parser::ReturnStmt&>(*stmt);
        if (s.value) walkExpr(*s.value);
        break;
    }
    case K::If: {
        const auto& s = static_cast<const wvmcc::parser::IfStmt&>(*stmt);
        walkExpr(s.cond);
        walkStmt(s.thenStmt);
        if (s.elseStmt) walkStmt(*s.elseStmt);
        break;
    }
    case K::While: {
        const auto& s = static_cast<const wvmcc::parser::WhileStmt&>(*stmt);
        walkExpr(s.cond);
        walkStmt(s.body);
        break;
    }
    case K::DoWhile: {
        const auto& s = static_cast<const wvmcc::parser::DoWhileStmt&>(*stmt);
        walkStmt(s.body);
        walkExpr(s.cond);
        break;
    }
    case K::For: {
        // 6.8.5p5: a declaration in the init clause scopes over the whole
        // loop, so the scope wraps cond/step/body too.
        const auto& s = static_cast<const wvmcc::parser::ForStmt&>(*stmt);
        pushScope();
        for (const auto& bi : s.init) walkItem(bi);
        if (s.cond) walkExpr(*s.cond);
        if (s.step) walkExpr(*s.step);
        walkStmt(s.body);
        popScope();
        break;
    }
    case K::Switch: {
        const auto& s = static_cast<const wvmcc::parser::SwitchStmt&>(*stmt);
        walkExpr(s.cond);
        walkStmt(s.body);
        break;
    }
    case K::Case: {
        const auto& s = static_cast<const wvmcc::parser::CaseStmt&>(*stmt);
        walkStmt(s.stmt);
        break;
    }
    case K::Default: {
        const auto& s = static_cast<const wvmcc::parser::DefaultStmt&>(*stmt);
        walkStmt(s.stmt);
        break;
    }
    case K::Label: {
        const auto& s = static_cast<const wvmcc::parser::LabelStmt&>(*stmt);
        walkStmt(s.stmt);
        break;
    }
    case K::Break:
    case K::Continue:
    case K::Goto:
    case K::Empty:
        // No sub-statement and no expression to evaluate.
        break;
    }
}

void AddressTakenAnalyzer::walkExpr(const wvmcc::parser::ExprPtr& expr) {
    if (!expr) return;

    using K = wvmcc::parser::Expr::Kind;
    switch (expr->kind) {
    case K::Unary: {
        const auto& e = static_cast<const wvmcc::parser::UnaryExpr&>(*expr);
        if (e.op == "&" && e.rhs && e.rhs->kind == K::Ident) {
            markAddressTaken(
                static_cast<const wvmcc::parser::IdentifierExpr&>(*e.rhs).name);
        }
        // `&*p`, `&a[i]`, `-x`, `!x`, … all still need their operand walked.
        walkExpr(e.rhs);
        break;
    }
    case K::PostfixUnary: {
        const auto& e = static_cast<const wvmcc::parser::PostfixUnaryExpr&>(*expr);
        walkExpr(e.base);
        break;
    }
    case K::Binary: {
        const auto& e = static_cast<const wvmcc::parser::BinaryExpr&>(*expr);
        walkExpr(e.lhs);
        walkExpr(e.rhs);
        break;
    }
    case K::Ternary: {
        const auto& e = static_cast<const wvmcc::parser::TernaryExpr&>(*expr);
        walkExpr(e.cond);
        walkExpr(e.thenExpr);
        walkExpr(e.elseExpr);
        break;
    }
    case K::Call: {
        const auto& e = static_cast<const wvmcc::parser::CallExpr&>(*expr);
        walkExpr(e.callee);
        for (const auto& arg : e.args) walkExpr(arg);
        break;
    }
    case K::Member: {
        const auto& e = static_cast<const wvmcc::parser::MemberExpr&>(*expr);
        walkExpr(e.base);
        break;
    }
    case K::Index: {
        const auto& e = static_cast<const wvmcc::parser::IndexExpr&>(*expr);
        walkExpr(e.base);
        walkExpr(e.index);
        break;
    }
    case K::Cast: {
        const auto& e = static_cast<const wvmcc::parser::CastExpr&>(*expr);
        walkExpr(e.expr);
        break;
    }
    case K::CompoundLiteral: {
        // The literal's initializer list is evaluated like any other, so
        // `(struct S){ &v }` takes v's address.
        const auto& e = static_cast<const wvmcc::parser::CompoundLiteral&>(*expr);
        walkInitializer(e.init);
        break;
    }
    case K::GenericSelection: {
        // The controlling expression is unevaluated (6.5.1.1p2) but the
        // selected association's expression is not, and which one is selected
        // is a typing question this walker does not answer -- so walk them
        // all. Over-approximating here spills a little too much; missing the
        // selected arm would emit a wrong address.
        const auto& e = static_cast<const wvmcc::parser::GenericSelectionExpr&>(*expr);
        walkExpr(e.controlling);
        for (const auto& assoc : e.assocs) walkExpr(assoc.expr);
        break;
    }
    case K::Sizeof: {
        // The operand is normally unevaluated, but it is evaluated when its
        // type is variably modified (6.5.3.4p2). Walking it unconditionally
        // costs a spill that a `sizeof(&x)` did not need, and never misses one.
        const auto& e = static_cast<const wvmcc::parser::SizeofExpr&>(*expr);
        walkExpr(e.expr);
        break;
    }
    case K::AlignOf: {
        const auto& e = static_cast<const wvmcc::parser::AlignOfExpr&>(*expr);
        walkExpr(e.expr);
        break;
    }
    case K::Ident:
        // Merely reading an identifier does not take its address.
        break;
    case K::Integer:
    case K::Float:
    case K::Char:
    case K::String:
        break;
    }
}

void AddressTakenAnalyzer::walkInitializer(const wvmcc::parser::InitializerPtr& init) {
    if (!init) return;
    if (init->kind == wvmcc::parser::Initializer::Kind::Expr) {
        walkExpr(init->expr);
        return;
    }
    // List: visit every clause, recursing into nested lists. Designator index
    // expressions are constant expressions today, but walking them costs
    // nothing and stays correct if that ever loosens.
    for (const auto& clause : init->clauses) {
        for (const auto& designator : clause.designators) {
            if (designator.index) walkExpr(*designator.index);
        }
        walkInitializer(clause.init);
    }
}

} // namespace wvmcc::parser
