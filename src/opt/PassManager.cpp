#include "PassManager.hpp"

#include "ConstantFolding.hpp"
#include "DeadBranchElimination.hpp"
#include "UnreachableCode.hpp"
#include "UnusedStaticFunctions.hpp"

namespace wvmcc::opt {

void PassManager::add(std::unique_ptr<AstPass> pass) {
    if (pass) passes_.push_back(std::move(pass));
}

bool PassManager::run(parser::TranslationUnit &tu) {
    bool any = false;
    for (;;) {
        bool changed = false;
        for (auto &p : passes_)
            if (p->run(tu)) changed = true;
        if (!changed) return any;
        any = true;
    }
}

void addDefaultPasses(PassManager &pm) {
    // Order: #311 constant folding, #312 dead branch elimination, #313
    // unreachable code elimination, #314 unused static function removal.
    pm.add(std::make_unique<ConstantFolding>());
    pm.add(std::make_unique<DeadBranchElimination>());
    pm.add(std::make_unique<UnreachableCodeElimination>());
    pm.add(std::make_unique<UnusedStaticFunctionRemoval>());
}

} // namespace wvmcc::opt
