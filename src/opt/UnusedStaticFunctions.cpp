#include "UnusedStaticFunctions.hpp"

#include <algorithm>
#include <string>
#include <unordered_set>
#include "AstRewriter.hpp"

namespace wvmcc::opt {

using namespace wvmcc::parser;

namespace {

// The identifier a declarator declares (the innermost Identifier layer).
std::string declaredName(const DeclaratorPtr &d) {
    for (DeclaratorPtr cur = d; cur;) {
        if (cur->kind == Declarator::Kind::Identifier) return cur->id.name;
        if (!cur->inner) break;
        cur = *cur->inner;
    }
    return std::string();
}

// Collects the name of every identifier expression, in every context.
struct ReferenceCollector : AstRewriter {
    std::unordered_set<std::string> names;
    void rewriteExpr(ExprPtr &slot, Context) override {
        if (slot->kind == Expr::Kind::Ident)
            names.insert(static_cast<IdentifierExpr &>(*slot).name);
    }
};

} // namespace

bool UnusedStaticFunctionRemoval::run(TranslationUnit &tu) {
    std::unordered_set<std::string> candidates;
    for (const auto &ext : tu.externals) {
        if (!ext) continue;
        auto *f = std::get_if<FunctionDefPtr>(&ext->decl);
        if (!f || !*f || !(*f)->specifiers.hasStorage(StorageClass::Static)) continue;
        std::string n = declaredName((*f)->declarator);
        if (!n.empty()) candidates.insert(n);
    }
    if (candidates.empty()) return false;

    ReferenceCollector refs;
    refs.walk(tu);
    std::unordered_set<std::string> unused;
    for (const auto &n : candidates)
        if (!refs.names.count(n)) unused.insert(n);
    if (unused.empty()) return false;

    // The definition and every file-scope declaration of the name. A
    // file-scope object cannot share the name of a function with internal
    // linkage (6.7p3), so every such declaration is one of the function's.
    auto removable = [&](const ExternalDeclPtr &ext) {
        if (!ext) return false;
        if (auto *f = std::get_if<FunctionDefPtr>(&ext->decl))
            return *f && unused.count(declaredName((*f)->declarator)) > 0;
        if (auto *d = std::get_if<DeclarationPtr>(&ext->decl))
            return *d && unused.count(declaredName((*d)->declarator)) > 0;
        return false;
    };
    auto &ex = tu.externals;
    ex.erase(std::remove_if(ex.begin(), ex.end(), removable), ex.end());
    return true;
}

} // namespace wvmcc::opt
