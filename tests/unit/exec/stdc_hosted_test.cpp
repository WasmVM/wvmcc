// #172: __STDC_HOSTED__ (6.10.8.1p1) is 1 in the default (Linkable) mode,
// which links the bundled libc, and 0 under -ffreestanding, which links none.
//
// Drives the real wvmcc binary and reads the value back through -E.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static const std::vector<std::string> candidates = {
    "./wvmcc", "../wvmcc", "./tests/wvmcc", "../tests/wvmcc",
    "../../wvmcc", "../../../wvmcc"
};

static std::string locate_wvmcc() {
    for (const auto& c : candidates) {
        if (std::FILE* f = std::fopen(c.c_str(), "r")) {
            std::fclose(f);
            return c;
        }
    }
    return {};
}

struct Result { int rc; std::string out; };

// Run `cmd`, capturing stdout and stderr together.
static Result run(const std::string& cmd) {
    Result r{127, {}};
    std::FILE* p = ::popen((cmd + " 2>&1").c_str(), "r");
    if (!p) return r;
    char buf[512];
    while (std::size_t n = std::fread(buf, 1, sizeof buf, p)) r.out.append(buf, n);
    int st = ::pclose(p);
    r.rc = (st == -1) ? 127 : (st >> 8);
    return r;
}

static bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

int main() {
    const std::string exe = locate_wvmcc();
    if (exe.empty()) {
        std::cerr << "cannot locate wvmcc\n";
        return 4;
    }
    std::ofstream("stdc_hosted.c") << "HOSTED __STDC_HOSTED__\n";

    int failures = 0;
    auto expect = [&](const std::string& flags, const std::string& want) {
        Result r = run(exe + flags + " -E stdc_hosted.c");
        if (r.rc != 0 || !has(r.out, want)) {
            std::cerr << "FAIL: wvmcc" << flags << " -E: want '" << want
                      << "' (rc=" << r.rc << ")\n" << r.out << "\n";
            ++failures;
        }
    };
    expect("", "HOSTED 1");                // default (Linkable): hosted
    expect(" -ffreestanding", "HOSTED 0"); // -ffreestanding: freestanding

    std::remove("stdc_hosted.c");
    if (failures) return 1;
    std::cout << "stdc_hosted_test: OK\n";
    return 0;
}
