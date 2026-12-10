#include "UnreachableCode.hpp"

#include "AstQueries.hpp"
#include "AstRewriter.hpp"

namespace wvmcc::opt {

using namespace wvmcc::parser;

namespace {

bool isJump(const StmtPtr &s) {
    if (!s) return false;
    switch (s->kind) {
    case Stmt::Kind::Return:
    case Stmt::Kind::Break:
    case Stmt::Kind::Continue:
    case Stmt::Kind::Goto:
        return true;
    default:
        return false;
    }
}

// Removes the unreachable statements of one block; returns whether it did.
bool pruneBlock(std::vector<BlockItemPtr> &items) {
    bool changed = false;
    bool unreachable = false;
    std::vector<BlockItemPtr> kept;
    kept.reserve(items.size());
    for (auto &bi : items) {
        const StmtPtr *st = bi ? std::get_if<StmtPtr>(&bi->item) : nullptr;
        if (!st) {
            // A declaration or `_Static_assert`: always kept, and it does not
            // make what follows reachable.
            kept.push_back(std::move(bi));
            continue;
        }
        if (unreachable) {
            if (hasInteriorEntry(*st)) {
                unreachable = false;
            } else {
                changed = true;
                continue;
            }
        }
        if (isJump(*st)) unreachable = true;
        kept.push_back(std::move(bi));
    }
    items = std::move(kept);
    return changed;
}

// Prunes every compound statement, innermost first.
class CompoundPruner : private AstRewriter {
public:
    bool run(TranslationUnit &tu) {
        changed_ = false;
        walk(tu);
        return changed_;
    }

private:
    void rewriteStmt(StmtPtr &slot) override {
        if (slot && slot->kind == Stmt::Kind::Compound
            && pruneBlock(static_cast<CompoundStmt &>(*slot).items))
            changed_ = true;
    }

    bool changed_ = false;
};

} // namespace

bool UnreachableCodeElimination::run(TranslationUnit &tu) {
    bool changed = CompoundPruner().run(tu);
    // Function bodies are block-item vectors, not statements, so the walker
    // does not offer them as a slot.
    for (auto &ext : tu.externals) {
        if (!ext) continue;
        if (auto *f = std::get_if<FunctionDefPtr>(&ext->decl))
            if (*f && pruneBlock((*f)->body)) changed = true;
    }
    return changed;
}

} // namespace wvmcc::opt
