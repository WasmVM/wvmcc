// #313: unreachable code elimination.
#pragma once

#include "PassManager.hpp"

namespace wvmcc::opt {

// In every block (a function body or a compound statement), removes the
// statements that follow a `return`, `break`, `continue` or `goto` of that
// block, up to the first statement control can enter other than at its start
// (hasInteriorEntry: a label, a `case` / `default` of an outer switch, a
// setjmp call). That statement and everything after it are kept. Declarations
// and `_Static_assert`s in the removed region are kept.
class UnreachableCodeElimination : public AstPass {
public:
    const char *name() const override { return "unreachable-code"; }
    bool run(parser::TranslationUnit &tu) override;
};

} // namespace wvmcc::opt
