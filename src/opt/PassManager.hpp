// #310: AST-to-AST passes and the manager that runs them between Semantic and
// codegen.
#pragma once

#include <memory>
#include <vector>
#include "../parser/AST.hpp"

namespace wvmcc::opt {

// One AST-to-AST transformation. A pass changes the tree in place and
// reports whether it changed anything. Passes share nothing but the tree.
class AstPass {
public:
    virtual ~AstPass() = default;
    virtual const char *name() const = 0;
    virtual bool run(parser::TranslationUnit &tu) = 0;
};

class PassManager {
public:
    void add(std::unique_ptr<AstPass> pass);
    bool empty() const { return passes_.empty(); }
    // Runs the passes in the order they were added, and runs all of them
    // again for as long as a round changes something. There is no bound on
    // the number of rounds. Returns whether anything changed.
    bool run(parser::TranslationUnit &tu);

private:
    std::vector<std::unique_ptr<AstPass>> passes_;
};

// Adds the passes wvmcc runs unless -O0 is given, in their order.
void addDefaultPasses(PassManager &pm);

} // namespace wvmcc::opt
