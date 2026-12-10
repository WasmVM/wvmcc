// #314: removes `static` function definitions that nothing in the translation
// unit refers to.
#pragma once

#include "PassManager.hpp"

namespace wvmcc::opt {

// A function definition whose own specifiers say `static` is removed when no
// identifier expression anywhere in the translation unit has its name, in any
// context (an unevaluated operand such as `sizeof(&f)` counts, and so does a
// call from the function's own body). References are matched by name, without
// resolving scopes, so a local or parameter of the same name keeps the
// function. File-scope declarations of the name (its prototypes) are removed
// with it; block-scope declarations are left in place.
//
// A function that becomes unreferenced because another one was removed goes
// in a later round of the pass manager's loop.
class UnusedStaticFunctionRemoval : public AstPass {
public:
    const char *name() const override { return "unused-static-functions"; }
    bool run(parser::TranslationUnit &tu) override;
};

} // namespace wvmcc::opt
