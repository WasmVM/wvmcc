// #311: constant folding. Replaces an operator or cast whose operands are all
// literals with a single literal of the expression's C type.
#pragma once

#include "PassManager.hpp"

namespace wvmcc::opt {

// What is folded, and what is left as written:
//
// - Only expressions evaluated when the program runs (AstRewriter's
//   Evaluated context). Constant positions, unevaluated operands and array
//   bounds are left alone.
// - Operands are integer constants, floating constants and unprefixed
//   character constants, or what an earlier fold produced from them.
// - Each step is computed in its own C type, rounded to nearest, with the
//   generated code's semantics where C leaves the behaviour undefined: integer
//   overflow wraps and a shift count is taken modulo the width.
// - Not folded, so the generated code still does what it does: integer
//   division or remainder by zero, signed division of the type's minimum by
//   -1, a floating value converted to an integer type whose range does not
//   hold it (or a NaN), and any cast
//   whose target is not an arithmetic type at least as wide as int.
class ConstantFolding : public AstPass {
public:
    const char *name() const override { return "constant-folding"; }
    bool run(parser::TranslationUnit &tu) override;
};

} // namespace wvmcc::opt
