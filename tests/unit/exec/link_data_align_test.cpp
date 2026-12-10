// #169: an object over-aligned with _Alignas keeps its alignment when its TU is
// linked from a separately compiled object. Such a TU carries its largest data
// alignment in a `wvmcc.data-align` custom section and the linker moves the TU's
// data by a multiple of it. Covered here:
//   - the section is written only for a TU with data aligned above 8, so a TU
//     without one is byte-for-byte the old format;
//   - the aligned TU linked first and linked second (.o), and pulled from an
//     archive through -l;
//   - a TU without the section is placed exactly where the linker placed it
//     before (the old 8-byte rebase);
//   - a section whose value is not a power of two is a link error naming the
//     object.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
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

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>{});
}

static const std::string kSection = "wvmcc.data-align";

// 13 bytes of data, so whatever follows it does not start on a 64-byte
// boundary by chance.
static const char* kPad =
    "static char pad[13] = {1};\n"
    "char *pad_addr(void) { return pad; }\n";

// The over-aligned TU. g_bad() is 0 when g is 64-aligned and both objects
// still hold their initial values.
static const char* kAligned =
    "static _Alignas(64) char g[8] = {7};\n"
    "static double d = 2.0;\n"
    "int g_bad(void) {\n"
    "    if ((unsigned long)g % 64 != 0) return 1;\n"
    "    if (g[0] != 7 || d != 2.0) return 2;\n"
    "    return 0;\n"
    "}\n";

// No object above 8: no section, so the old rebase applies.
static const char* kPlain =
    "static char q[5] = {3};\n"
    "char *q_addr(void) { return q; }\n";

static const char* kMain =
    "char *pad_addr(void); int g_bad(void);\n"
    "int main(void) {\n"
    "    if (pad_addr()[0] != 1) return 10;\n"
    "    return g_bad();\n"
    "}\n";

// Exit code = q's address. pad is 13 bytes at TU-local 8, so the old rebase
// (next TU at the data top rounded up to 8) puts q at 24.
static const char* kPlainMain =
    "char *pad_addr(void); char *q_addr(void);\n"
    "int main(void) {\n"
    "    if (pad_addr()[0] != 1 || q_addr()[0] != 3) return 200;\n"
    "    return (int)(unsigned long)q_addr();\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";

    std::ofstream("t169_pad.c") << kPad;
    std::ofstream("t169_aligned.c") << kAligned;
    std::ofstream("t169_plain.c") << kPlain;
    std::ofstream("t169_main.c") << kMain;
    std::ofstream("t169_pmain.c") << kPlainMain;
    for (const char* f : {"t169_pad", "t169_aligned", "t169_plain", "t169_main", "t169_pmain"}) {
        EXPECT(run(wvmcc + " -c " + f + ".c -o " + f + ".o") == 0, "-c");
    }

    // The section appears only for the TU with data aligned above 8, and holds 64.
    for (const char* f : {"t169_pad.o", "t169_plain.o", "t169_main.o", "t169_pmain.o"}) {
        EXPECT(slurp(f).find(kSection) == std::string::npos,
               "no wvmcc.data-align section without over-aligned data");
    }
    std::string aligned = slurp("t169_aligned.o");
    const size_t at = aligned.find(kSection);
    EXPECT(at != std::string::npos, "the over-aligned TU carries wvmcc.data-align");
    const size_t valueAt = at + kSection.size();
    EXPECT(at != std::string::npos && valueAt < aligned.size() &&
               (unsigned char)aligned[valueAt] == 64,
           "wvmcc.data-align holds 64");

    // Aligned TU linked first, then second; then pulled from an archive.
    EXPECT(run(wvmcc + " t169_aligned.o t169_pad.o t169_main.o" + libc
               + " -o t169_first.wasm") == 0, "link: aligned TU first");
    EXPECT(run(wvmcc + " t169_pad.o t169_aligned.o t169_main.o" + libc
               + " -o t169_second.wasm") == 0, "link: aligned TU second");
    EXPECT(run(std::string("'") + WASMVM_AR_EXE + "' create libt169.a t169_aligned.o") == 0,
           "archive the aligned TU");
    EXPECT(run(wvmcc + " t169_pad.o t169_main.o -L . -lt169" + libc
               + " -o t169_ar.wasm") == 0, "link: aligned TU through -l");
    // Old format: neither TU has the section.
    EXPECT(run(wvmcc + " t169_pad.o t169_plain.o t169_pmain.o" + libc
               + " -o t169_plain.wasm") == 0, "link: no section anywhere");

    // A value that is not a power of two (64 -> 48) is refused by name.
    if (at != std::string::npos && valueAt < aligned.size()) {
        aligned[valueAt] = 48;
        std::ofstream("t169_bad.o", std::ios::binary) << aligned;
        EXPECT(run(wvmcc + " t169_pad.o t169_bad.o t169_main.o" + libc
                   + " -o t169_bad.wasm 2> t169_bad.err") != 0,
               "link refuses a non-power-of-two wvmcc.data-align");
        const std::string err = slurp("t169_bad.err");
        EXPECT(err.find("t169_bad.o") != std::string::npos &&
                   err.find("not a power of two") != std::string::npos,
               "the error names the object and the bad value");
        if (failures) std::cerr << "link stderr: " << err;
    }

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t169_first.wasm") == 0, "aligned TU first: g is 64-aligned");
    EXPECT(run(vm + "t169_second.wasm") == 0, "aligned TU second: g is 64-aligned");
    EXPECT(run(vm + "t169_ar.wasm") == 0, "archive member: g is 64-aligned");
    EXPECT(run(vm + "t169_plain.wasm") == 24, "no section: q placed as before (24)");
#endif

    for (const char* f : {"t169_pad.c", "t169_aligned.c", "t169_plain.c", "t169_main.c",
                          "t169_pmain.c", "t169_pad.o", "t169_aligned.o", "t169_plain.o",
                          "t169_main.o", "t169_pmain.o", "t169_bad.o", "t169_bad.err",
                          "libt169.a", "t169_first.wasm", "t169_second.wasm", "t169_ar.wasm",
                          "t169_plain.wasm", "t169_bad.wasm"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // Placement is only checked by running the programs; without wasmvm report
    // a skip (kSkip, CMake's SKIP_RETURN_CODE) rather than a pass.
    constexpr int kSkip = 77;
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return kSkip;
#else
    std::cout << "all link-data-align tests passed\n";
    return 0;
#endif
}
