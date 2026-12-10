// #322: integer constant expressions that need context Semantic has.
// - A case label `sizeof obj` (C1) and `sizeof a / sizeof a[0]` (C2) are
//   accepted and dispatch to the right branch, including when a declaration in
//   the switch body, before the label, hides an outer object of the same name.
// - The memory index of __builtin_wvmcc_memory_size / _grow may be an
//   enumeration constant, or an expression of one (C3), and selects that
//   memory. Built freestanding (codegen declares the memories) and linked
//   (crt0 does), with and without -O0.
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

// Exit 0 when every dispatch is right; otherwise the number of the first
// that is not.
static const char* kCaseProgram =
    "struct S { int a, b, c; };\n"
    "static int pick(int x) {\n"
    "    struct S s; int a[3];\n"
    "    (void)s; (void)a;\n"
    "    switch (x) {\n"
    "    case sizeof s: return 1;\n"
    "    case sizeof a / sizeof a[0]: return 2;\n"
    "    default: return 9;\n"
    "    }\n"
    "}\n"
    "static int hidden(int x) {\n"
    "    int s = 0; (void)s;\n"
    "    switch (x) {\n"
    "        double s;\n"
    "    case sizeof s: return 1;\n"
    "    default: return 2;\n"
    "    }\n"
    "}\n"
    "int main(void) {\n"
    "    if (pick(12) != 1) return 1;\n"
    "    if (pick(3) != 2) return 2;\n"
    "    if (pick(4) != 9) return 3;\n"
    "    if (hidden(8) != 1) return 4;\n"
    "    if (hidden(4) != 2) return 5;\n"
    "    return 0;\n"
    "}\n";

// Memories 2 and 3 are named only through EA; the literal indices cross-check
// which memory each form reached.
static const char* kMemProgram =
    "enum { EA = 2 };\n"
    "int main(void) {\n"
    "    long s2 = __builtin_wvmcc_memory_size(EA);\n"
    "    long s3 = __builtin_wvmcc_memory_size(EA + 1);\n"
    "    if (s2 < 1 || s3 < 1) return 1;\n"
    "    if (__builtin_wvmcc_memory_grow(EA, 1) != s2) return 2;\n"
    "    if (__builtin_wvmcc_memory_size(2) != s2 + 1) return 3;\n"
    "    if (__builtin_wvmcc_memory_size(3) != s3) return 4;\n"
    "    if (__builtin_wvmcc_memory_grow(EA + 1, 2) != s3) return 5;\n"
    "    if (__builtin_wvmcc_memory_size(3) != s3 + 2) return 6;\n"
    "    if (__builtin_wvmcc_memory_size(EA) != s2 + 1) return 7;\n"
    "    return 0;\n"
    "}\n";

// Only the enumeration constant names the memory: the pre-pass that declares
// the memories must see it too.
static const char* kMemOnlyEnumProgram =
    "enum { EA = 4 };\n"
    "int main(void) {\n"
    "    long s = __builtin_wvmcc_memory_size(EA);\n"
    "    if (s < 1) return 1;\n"
    "    if (__builtin_wvmcc_memory_grow(EA, 1) != s) return 2;\n"
    "    if (__builtin_wvmcc_memory_size(EA) != s + 1) return 3;\n"
    "    return 0;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libs = " -L " RUNTIME_LIBDIR;

    std::ofstream("t322_case.c") << kCaseProgram;
    std::ofstream("t322_mem.c") << kMemProgram;
    std::ofstream("t322_memenum.c") << kMemOnlyEnumProgram;

    struct Build { const char* src; const char* out; std::string flags; };
    const Build builds[] = {
        {"t322_case.c", "t322_case_fs.wasm", " -ffreestanding"},
        {"t322_case.c", "t322_case_fs0.wasm", " -ffreestanding -O0"},
        {"t322_case.c", "t322_case_ln.wasm", libs},
        {"t322_mem.c", "t322_mem_fs.wasm", " -ffreestanding"},
        {"t322_mem.c", "t322_mem_fs0.wasm", " -ffreestanding -O0"},
        {"t322_mem.c", "t322_mem_ln.wasm", libs},
        {"t322_memenum.c", "t322_memenum_fs.wasm", " -ffreestanding"},
        {"t322_memenum.c", "t322_memenum_ln0.wasm", libs + " -O0"},
    };
    bool built[sizeof builds / sizeof builds[0]] = {};
    for (size_t i = 0; i < sizeof builds / sizeof builds[0]; ++i) {
        const auto& b = builds[i];
        built[i] = run(wvmcc + b.flags + " " + b.src + " -o " + b.out) == 0;
        EXPECT(built[i], (std::string("build ") + b.out).c_str());
    }

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    for (size_t i = 0; i < sizeof builds / sizeof builds[0]; ++i) {
        if (!built[i]) continue;   // already reported
        int rc = run(vm + builds[i].out);
        if (rc != 0) std::fprintf(stderr, "%s exited %d\n", builds[i].out, rc);
        EXPECT(rc == 0, (std::string("run ") + builds[i].out).c_str());
    }
#endif

    for (const char* f : {"t322_case.c", "t322_mem.c", "t322_memenum.c"}) std::remove(f);
    for (const auto& b : builds) std::remove(b.out);
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all ice-context tests passed\n";
    return 0;
#endif
}
