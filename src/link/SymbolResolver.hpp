#pragma once

#include "LinkContext.hpp"

namespace wvmcc::link::resolve {

// Walk the merged output's imports. For each function import:
//   * If its `module` is in the host-runtime allow-list (sys_proc, sys_fs):
//     leave it as a runtime-provided import.
//   * Otherwise, look up an exported function with the matching name; if
//     found, drop the import and rewrite every funcidx reference that
//     pointed at it to point at the resolved local index instead.
//
// Subsequent function indices (later imports + defined funcs) shift down
// by the number of resolved imports.
//
// Non-function imports are passed through unchanged in this issue;
// resolving cross-module memory / global / table imports lands when M2-L6
// crt0 needs to satisfy env.__* (which it currently does directly).
void resolveImports(LinkContext& ctx);

// Drop imports that nothing in the (post-DCE) module references and that are
// not runtime contracts (host modules / env runtime state). A declared-but-
// unused `extern` imposes no link requirement (C 6.9p5), so such an unresolved
// import must be removed rather than reported as undefined — leaving it would
// make the module fail to instantiate. Reindexes the function and global index
// spaces like resolveImports. Run after DCE (which may strip the last user of
// an import) and before diagnostics.
void pruneUnreferencedImports(LinkContext& ctx);

// #220: run between resolveImports and crt0. crt0 replaces the runtime
// global imports (env.__stack_pointer, env.__heap_base) with local globals at
// indices 0/1 without rewriting any global index, which is only right when no
// other global import is left. So first drop the global imports nothing
// references, then report each remaining non-runtime one as an undefined
// reference. Before this, an unresolved data import shifted every global
// index by one: a referenced one read __heap_base's value instead, and an
// unused one took over the stack pointer's references and was then reported.
void checkGlobalImportsBeforeCrt0(LinkContext& ctx);

// #152: drop every export named in ctx.linkOnlyExports. Those exports are the
// linkable objects' symbol table — resolution and crt0 look names up in them —
// not the module's interface, which is what the final module should export.
// No index space changes. Run after crt0 and before DCE, so a function that
// only its symbol-table export kept alive is swept.
void stripLinkOnlyExports(LinkContext& ctx);

} // namespace wvmcc::link::resolve
