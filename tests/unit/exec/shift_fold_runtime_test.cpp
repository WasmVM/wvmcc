// #338: a constant shift whose operands have different widths is folded to
// what the unfolded code computes. The same program is built with the default
// passes (the shifts folded) and with -O0 (computed by the generated code),
// run, and the printed values compared.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

static int failures = 0;
#define EXPECT(cond, msg)                                                     \
    do {                                                                      \
        if (!(cond)) { std::fprintf(stderr, "FAIL: %s (%s:%d)\n", msg,        \
                                    __FILE__, __LINE__); ++failures; }        \
    } while (0)

static int run(const std::string& cmd) {
    int rc = std::system(cmd.c_str());
    return (rc == -1) ? 127 : (rc >> 8);
}

// Standard output of `cmd`, and its exit status in `rc`.
static std::string capture(const std::string& cmd, int& rc) {
    std::string out;
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) { rc = 127; return out; }
    char buf[256];
    while (std::fgets(buf, sizeof buf, p)) out += buf;
    int st = pclose(p);
    rc = (st == -1) ? 127 : (st >> 8);
    return out;
}

static const int kLines = 9;

// One line per shift: a wider left operand, a narrower one, counts at or
// past the width and negative counts, signed and unsigned right shifts.
static const char* kProgram =
    "int printf(const char *, ...);\n"
    "typedef unsigned long long u64;\n"
    "static void p(u64 v) { printf(\"%llx\\n\", v); }\n"
    "int main(void) {\n"
    "    p((u64)4 << 60);\n"
    "    p(4ull << 60u);\n"
    "    p((u64)(1 << 33L));\n"
    "    p((u64)(1LL << -1));\n"
    "    p((u64)(1 << -1LL));\n"
    "    p((u64)(-16LL >> 2u));\n"
    "    p((u64)(0x80000000u >> 31LL));\n"
    "    p((u64)(-8 >> 33LL));\n"
    "    p((u64)(1u << 40ULL));\n"
    "    return 0;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libs = " -L " RUNTIME_LIBDIR;

    std::ofstream("t338_shift.c") << kProgram;
    const char* outs[2] = {"t338_shift.wasm", "t338_shift0.wasm"};
    const std::string flags[2] = {libs, libs + " -O0"};
    bool built[2];
    for (int i = 0; i < 2; ++i) {
        built[i] = run(wvmcc + flags[i] + " t338_shift.c -o " + outs[i]) == 0;
        EXPECT(built[i], (std::string("build ") + outs[i]).c_str());
    }

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    std::string got[2];
    for (int i = 0; i < 2; ++i) {
        if (!built[i]) continue;   // already reported
        int rc = 0;
        got[i] = capture(vm + outs[i], rc);
        EXPECT(rc == 0, (std::string("run ") + outs[i]).c_str());
        int lines = 0;
        for (char c : got[i]) lines += c == '\n';
        if (lines != kLines)
            std::fprintf(stderr, "%s printed %d lines, want %d:\n%s", outs[i], lines, kLines,
                         got[i].c_str());
        EXPECT(lines == kLines, (std::string("output of ") + outs[i]).c_str());
    }
    if (built[0] && built[1] && got[0] != got[1])
        std::fprintf(stderr, "folded:\n%s-O0:\n%s", got[0].c_str(), got[1].c_str());
    EXPECT(!built[0] || !built[1] || got[0] == got[1], "folded and -O0 results differ");
#endif

    std::remove("t338_shift.c");
    for (const char* o : outs) std::remove(o);
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "shift-fold runtime test passed\n";
    return 0;
#endif
}
