// #310, optimizations#10: -O0, -Os and -O2 are accepted on every driver
// path; other -O forms stay unknown options. The last -O option given wins.
//
// Drives the real wvmcc binary.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>

#ifndef WVMCC_EXE
#error "WVMCC_EXE must be defined"
#endif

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

int main() {
    const std::string exe = WVMCC_EXE;
    const std::string src = "opt_flag.c";
    std::ofstream(src) << "int main(void) { return 2 + 3 - 5; }\n";
    const std::string out = "opt_flag_out.wasm";

    int failures = 0;
    for (const std::string flag : {"-O0", "-Os", "-O2"}) {
        for (const std::string mode : {"-c", "-ffreestanding", ""}) {
            Result r = run(exe + " " + flag + " " + mode + " -o " + out + " " + src);
            if (r.rc != 0) {
                std::cerr << "FAIL: wvmcc " << flag << " " << mode << ": rc=" << r.rc << "\n"
                          << r.out << "\n";
                ++failures;
            }
            std::remove(out.c_str());
        }
    }
    // The last -O option wins: the linker's optimize phase (named in -v's
    // phase log) runs after `-O0 -O2` and `-O0 -Os`, not after `-O2 -O0`.
    for (const auto& [flags, wantPhase] : {std::pair<std::string, bool>{"-O0 -O2", true},
                                           {"-O0 -Os", true},
                                           {"-O2 -O0", false}}) {
        Result r = run(exe + " " + flags + " -v -o " + out + " " + src);
        const bool phase = r.out.find("phase: optimize") != std::string::npos;
        if (r.rc != 0 || phase != wantPhase) {
            std::cerr << "FAIL: wvmcc " << flags << " -v: rc=" << r.rc << ", optimize phase "
                      << (phase ? "ran" : "did not run") << "\n" << r.out << "\n";
            ++failures;
        }
        std::remove(out.c_str());
    }
    for (const std::string flag : {"-O1", "-O3", "-Oz", "-O"}) {
        Result r = run(exe + " " + flag + " -c -o " + out + " " + src);
        if (r.rc == 0 || r.out.find("unknown option '" + flag + "'") == std::string::npos) {
            std::cerr << "FAIL: wvmcc " << flag << ": want an unknown-option error (rc="
                      << r.rc << ")\n" << r.out << "\n";
            ++failures;
        }
        std::remove(out.c_str());
    }

    std::remove(src.c_str());
    if (failures) return 1;
    std::cout << "opt_flag_test: OK\n";
    return 0;
}
