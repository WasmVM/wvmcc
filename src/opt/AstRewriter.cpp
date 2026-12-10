#include "AstRewriter.hpp"

namespace wvmcc::opt {

using namespace wvmcc::parser;

void AstRewriter::walk(TranslationUnit &tu) {
    seen_.clear();
    for (auto &ext : tu.externals)
        if (ext) walkExternal(*ext);
}

void AstRewriter::walkExternal(ExternalDecl &ext) {
    if (auto *f = std::get_if<FunctionDefPtr>(&ext.decl)) {
        if (*f) walkFunction(**f);
    } else if (auto *d = std::get_if<DeclarationPtr>(&ext.decl)) {
        if (*d) walkDeclaration(**d, /*fileScope=*/true);
    } else if (auto *sa = std::get_if<ExternalDecl::StaticAssertPtr>(&ext.decl)) {
        if (*sa) walkStaticAssert(**sa);
    }
}

void AstRewriter::walkFunction(FunctionDef &f) {
    walkSpecifiers(f.specifiers);
    if (f.declarator) walkDeclarator(*f.declarator);
    for (auto &p : f.params) walkParameter(p);
    for (auto &bi : f.body)
        if (bi) walkBlockItem(*bi);
}

void AstRewriter::walkDeclaration(Declaration &d, bool fileScope) {
    walkSpecifiers(d.specifiers);
    if (d.declarator) walkDeclarator(*d.declarator);
    if (d.initializer && *d.initializer) {
        // 6.7.9p4: the initializer of an object with static or thread storage
        // duration is a constant expression (or a list of them).
        const bool staticStorage = fileScope
            || d.specifiers.hasStorage(StorageClass::Static)
            || d.specifiers.hasStorage(StorageClass::Extern)
            || d.specifiers.hasStorage(StorageClass::ThreadLocal);
        walkInit(**d.initializer, staticStorage ? Context::Constant : Context::Evaluated);
    }
}

void AstRewriter::walkBlockItem(BlockItem &bi) {
    if (auto *d = std::get_if<DeclarationPtr>(&bi.item)) {
        if (*d) walkDeclaration(**d, /*fileScope=*/false);
    } else if (auto *s = std::get_if<StmtPtr>(&bi.item)) {
        walkStmt(*s);
    } else if (auto *sa = std::get_if<ExternalDecl::StaticAssertPtr>(&bi.item)) {
        if (*sa) walkStaticAssert(**sa);
    }
}

void AstRewriter::walkStaticAssert(ExternalDecl::StaticAssert &sa) {
    walkExpr(sa.expr, Context::Constant);
    walkExpr(sa.message, Context::Constant);
}

void AstRewriter::walkStmt(StmtPtr &slot) {
    if (!slot) return;
    using K = Stmt::Kind;
    switch (slot->kind) {
    case K::Expr:
        walkExpr(static_cast<ExprStmt &>(*slot).expr, Context::Evaluated);
        break;
    case K::Compound:
        for (auto &bi : static_cast<CompoundStmt &>(*slot).items)
            if (bi) walkBlockItem(*bi);
        break;
    case K::If: {
        auto &s = static_cast<IfStmt &>(*slot);
        walkExpr(s.cond, Context::Evaluated);
        walkStmt(s.thenStmt);
        if (s.elseStmt) walkStmt(*s.elseStmt);
        break;
    }
    case K::While: {
        auto &s = static_cast<WhileStmt &>(*slot);
        walkExpr(s.cond, Context::Evaluated);
        walkStmt(s.body);
        break;
    }
    case K::DoWhile: {
        auto &s = static_cast<DoWhileStmt &>(*slot);
        walkStmt(s.body);
        walkExpr(s.cond, Context::Evaluated);
        break;
    }
    case K::For: {
        auto &s = static_cast<ForStmt &>(*slot);
        for (auto &bi : s.init)
            if (bi) walkBlockItem(*bi);
        if (s.cond) walkExpr(*s.cond, Context::Evaluated);
        if (s.step) walkExpr(*s.step, Context::Evaluated);
        walkStmt(s.body);
        break;
    }
    case K::Return: {
        auto &s = static_cast<ReturnStmt &>(*slot);
        if (s.value) walkExpr(*s.value, Context::Evaluated);
        break;
    }
    case K::Switch: {
        auto &s = static_cast<SwitchStmt &>(*slot);
        walkExpr(s.cond, Context::Evaluated);
        walkStmt(s.body);
        break;
    }
    case K::Case: {
        auto &s = static_cast<CaseStmt &>(*slot);
        walkExpr(s.value, Context::Constant);
        walkStmt(s.stmt);
        break;
    }
    case K::Default:
        walkStmt(static_cast<DefaultStmt &>(*slot).stmt);
        break;
    case K::Label:
        walkStmt(static_cast<LabelStmt &>(*slot).stmt);
        break;
    case K::Break:
    case K::Continue:
    case K::Goto:
    case K::Empty:
        break;
    }
    rewriteStmt(slot);
}

void AstRewriter::walkExpr(ExprPtr &slot, Context ctx) {
    if (!slot) return;
    using K = Expr::Kind;
    switch (slot->kind) {
    case K::Ident:
    case K::Integer:
    case K::Float:
    case K::Char:
    case K::String:
        break;
    case K::Unary:
        walkExpr(static_cast<UnaryExpr &>(*slot).rhs, ctx);
        break;
    case K::PostfixUnary:
        walkExpr(static_cast<PostfixUnaryExpr &>(*slot).base, ctx);
        break;
    case K::Binary: {
        auto &e = static_cast<BinaryExpr &>(*slot);
        walkExpr(e.lhs, ctx);
        walkExpr(e.rhs, ctx);
        break;
    }
    case K::Ternary: {
        auto &e = static_cast<TernaryExpr &>(*slot);
        walkExpr(e.cond, ctx);
        walkExpr(e.thenExpr, ctx);
        walkExpr(e.elseExpr, ctx);
        break;
    }
    case K::Call: {
        auto &e = static_cast<CallExpr &>(*slot);
        walkExpr(e.callee, ctx);
        for (auto &a : e.args) walkExpr(a, ctx);
        walkType(e.vaArgType);
        break;
    }
    case K::Member:
        walkExpr(static_cast<MemberExpr &>(*slot).base, ctx);
        break;
    case K::Index: {
        auto &e = static_cast<IndexExpr &>(*slot);
        walkExpr(e.base, ctx);
        walkExpr(e.index, ctx);
        break;
    }
    case K::Cast: {
        auto &e = static_cast<CastExpr &>(*slot);
        walkType(e.type);
        if (e.typeName) walkTypeName(*e.typeName);
        walkExpr(e.expr, ctx);
        break;
    }
    case K::Sizeof: {
        auto &e = static_cast<SizeofExpr &>(*slot);
        if (e.type) walkType(*e.type);
        if (e.typeSpecs) walkSpecifiers(*e.typeSpecs);
        if (e.typeName) walkTypeName(*e.typeName);
        walkExpr(e.expr, Context::Unevaluated);
        break;
    }
    case K::AlignOf: {
        auto &e = static_cast<AlignOfExpr &>(*slot);
        walkType(e.type);
        if (e.typeSpecs) walkSpecifiers(*e.typeSpecs);
        if (e.typeName) walkTypeName(*e.typeName);
        walkExpr(e.expr, Context::Unevaluated);
        break;
    }
    case K::CompoundLiteral: {
        auto &e = static_cast<CompoundLiteral &>(*slot);
        walkType(e.type);
        if (e.typeName) walkTypeName(*e.typeName);
        if (e.init) walkInit(*e.init, ctx);
        break;
    }
    case K::GenericSelection: {
        auto &e = static_cast<GenericSelectionExpr &>(*slot);
        walkExpr(e.controlling, Context::Unevaluated);
        // The selection is not recorded on the node, so every association's
        // expression gets the context of the `_Generic` itself.
        for (auto &a : e.assocs) {
            walkType(a.type);
            if (a.typeName) walkTypeName(*a.typeName);
            walkExpr(a.expr, ctx);
        }
        break;
    }
    }
    rewriteExpr(slot, ctx);
}

void AstRewriter::walkInit(Initializer &in, Context ctx) {
    if (in.kind == Initializer::Kind::Expr) {
        walkExpr(in.expr, ctx);
        return;
    }
    for (auto &c : in.clauses) {
        for (auto &des : c.designators)
            if (des.kind == Designator::Kind::Index && des.index)
                walkExpr(*des.index, Context::Constant);
        if (c.init) walkInit(*c.init, ctx);
    }
}

void AstRewriter::walkSpecifiers(DeclarationSpecifiers &s) {
    for (auto &e : s.alignExprs) walkExpr(e, Context::Constant);
    for (auto &ts : s.typeSpecifiers) {
        if (ts.su) walkStructSpec(*ts.su);
        if (ts.en && seen_.insert(ts.en.get()).second) {
            for (auto &en : ts.en->enumerators)
                if (en.value) walkExpr(*en.value, Context::Constant);
        }
        if (ts.atomicInner) walkSpecifiers(*ts.atomicInner);
        // ts.typedefDecl refers to a declaration that is walked where it is
        // written; it is not followed here.
    }
}

void AstRewriter::walkStructSpec(StructOrUnionSpecifier &su) {
    if (!seen_.insert(&su).second) return;
    for (auto &m : su.members) {
        walkSpecifiers(m.specifiers);
        for (auto &sd : m.declarators) {
            if (sd.declarator) walkDeclarator(*sd.declarator);
            if (sd.bitfieldWidth) walkExpr(*sd.bitfieldWidth, Context::Constant);
        }
    }
}

void AstRewriter::walkDeclarator(Declarator &d) {
    if (d.inner && *d.inner) walkDeclarator(**d.inner);
    if (d.array.size) walkExpr(*d.array.size, Context::ArrayBound);
    for (auto &p : d.function.params) walkParameter(p);
}

void AstRewriter::walkParameter(Parameter &p) {
    walkSpecifiers(p.specifiers);
    if (p.declarator) walkDeclarator(*p.declarator);
    // Never set by the parser (C has no default arguments); walked so that
    // every expression slot is reached.
    if (p.defaultValue) walkExpr(*p.defaultValue, Context::Evaluated);
}

void AstRewriter::walkTypeName(TypeNameDecl &tn) {
    walkSpecifiers(tn.specs);
    if (tn.absDecl) walkDeclarator(*tn.absDecl);
}

void AstRewriter::walkType(TypeNodePtr &t) {
    if (!t || !visitTypeTrees_) return;
    if (!seen_.insert(t.get()).second) return;
    walkType(t->pointee);
    walkType(t->element);
    if (t->sizeExpr) walkExpr(*t->sizeExpr, Context::ArrayBound);
    for (auto &p : t->params) walkType(p);
    if (t->su) walkStructSpec(*t->su);
}

} // namespace wvmcc::opt
