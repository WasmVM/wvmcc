// #312: removes the branches a constant condition makes unreachable.
#pragma once

#include "PassManager.hpp"

namespace wvmcc::opt {

// A condition or operand is constant when it is an integer, character,
// floating or string literal (a string literal is always true). Casts and
// `sizeof` are not recognised; constant folding (#311) turns the expressions
// it can into literals first.
//
// Statements:
//   if (1) S [else T]  -> S        unless T has an interior entry
//   if (0) S else T    -> T        unless S has an interior entry
//   if (0) S           -> ;        unless S has an interior entry
//   while (0) S        -> ;        unless S has an interior entry
//   for (I; 0; E) S    -> I        unless S has an interior entry: nothing
//                                  (`;`), I's expression statement, or a
//                                  block holding I's declarations
// An interior entry is what hasInteriorEntry (AstQueries) reports: a label, a
// case / default of an enclosing switch, or a setjmp call.
//
// Expressions, only in evaluated positions:
//   0 && x -> 0      1 && x -> x != 0
//   1 || x -> 1      0 || x -> x != 0
//   c ? a : b -> the chosen arm, when the types of both arms are arithmetic
//   types known without local-variable types (literals, casts to a type
//   spelled with keywords, sizeof / _Alignof, and operators over these). If
//   the two types differ, the chosen arm is cast to their common type.
//   Otherwise the ?: is left as is.
class DeadBranchElimination : public AstPass {
public:
    const char *name() const override { return "dead-branch-elimination"; }
    bool run(parser::TranslationUnit &tu) override;
};

} // namespace wvmcc::opt
