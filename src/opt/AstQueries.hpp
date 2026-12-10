// #315: questions about the AST that more than one pass asks.
#pragma once

#include "../parser/AST.hpp"

namespace wvmcc::opt {

// Whether control can reach a position inside `s` other than by entering `s`
// at its start, so that `s` cannot be removed even when its start is never
// reached:
//   - a label (a `goto` can jump to it);
//   - a `case` or `default` label that belongs to a `switch` outside `s`
//     (those of a `switch` inside `s` are reached only through that switch);
//   - a setjmp call (`__builtin_setjmp`). This one is conservative: a setjmp
//     that never runs cannot be returned to, but codegen's setjmp lowering
//     turns each site into a synthetic label and has not been checked (#315).
// A null `s` has none.
bool hasInteriorEntry(const parser::StmtPtr &s);

} // namespace wvmcc::opt
