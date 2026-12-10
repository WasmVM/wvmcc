// #310: PassManager runs its passes in order and repeats the whole sequence
// until a round changes nothing.
#include <iostream>
#include <memory>
#include <string>
#include "opt/PassManager.hpp"

using namespace wvmcc;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// Reports a change on its first `changes` runs, then none.
struct CountdownPass : opt::AstPass {
    CountdownPass(const char *n, int changes, std::string &log)
        : n_(n), left_(changes), log_(log) {}
    const char *name() const override { return n_; }
    bool run(parser::TranslationUnit &) override {
        log_ += n_;
        if (left_ == 0) return false;
        --left_;
        return true;
    }
    const char *n_;
    int left_;
    std::string &log_;
};

int main() {
    parser::TranslationUnit tu;

    {   // No passes: nothing runs, nothing changes.
        opt::PassManager pm;
        check(pm.empty(), "new manager is not empty");
        check(!pm.run(tu), "empty manager reports a change");
    }
    {   // A changes on its first two runs, B never: three rounds, in order.
        std::string log;
        opt::PassManager pm;
        pm.add(std::make_unique<CountdownPass>("A", 2, log));
        pm.add(std::make_unique<CountdownPass>("B", 0, log));
        check(pm.run(tu), "manager does not report the change");
        check(log == "ABABAB", "run order: got '" + log + "', want 'ABABAB'");
    }
    {   // No pass changes anything: one round.
        std::string log;
        opt::PassManager pm;
        pm.add(std::make_unique<CountdownPass>("A", 0, log));
        pm.add(std::make_unique<CountdownPass>("B", 0, log));
        check(!pm.run(tu), "manager reports a change no pass made");
        check(log == "AB", "run order: got '" + log + "', want 'AB'");
    }

    if (failures) return 1;
    std::cout << "pass_manager_test: OK\n";
    return 0;
}
