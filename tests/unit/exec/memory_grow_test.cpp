// #162: a C program grows mem[0] and mem[3] with __builtin_wvmcc_memory_grow,
// memory.size follows, the new pages are usable, and growing past the maximum
// declared with --max-memory returns -1 and leaves the memory as it was. Run
// both freestanding (codegen declares the memories) and linked (crt0 does).
// Also: --max-memory is rejected where it cannot apply.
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

// Exit 0 when every step holds; otherwise the number of the first step that
// did not. Run with --max-memory=0:64 --max-memory=3:4.
static const char* kProgram =
    "static volatile long *at(unsigned long mem, unsigned long off)\n"
    "{ return (volatile long *)((mem << 60) | off); }\n"
    "int main(void){\n"
    "    long s0 = __builtin_wvmcc_memory_size(0);\n"
    "    if (s0 < 1 || s0 > 62) return 1;\n"
    "    if (__builtin_wvmcc_memory_grow(0, 1) != s0) return 2;\n"
    "    if (__builtin_wvmcc_memory_size(0) != s0 + 1) return 3;\n"
    "    *at(0, (unsigned long)(s0 + 1) * 65536 - 8) = 5;\n"
    "    if (*at(0, (unsigned long)(s0 + 1) * 65536 - 8) != 5) return 4;\n"
    "    if (__builtin_wvmcc_memory_grow(0, 64) != -1) return 5;\n"
    "    if (__builtin_wvmcc_memory_size(0) != s0 + 1) return 6;\n"
    "    if (__builtin_wvmcc_memory_grow(0, 64 - (s0 + 1)) != s0 + 1) return 7;\n"
    "    if (__builtin_wvmcc_memory_size(0) != 64) return 8;\n"
    "    if (__builtin_wvmcc_memory_size(3) != 1) return 9;\n"
    "    if (__builtin_wvmcc_memory_grow(3, 1) != 1) return 10;\n"
    "    if (__builtin_wvmcc_memory_size(3) != 2) return 11;\n"
    "    *at(3, 0x1FFF8) = 7;\n"
    "    if (*at(3, 0x1FFF8) != 7) return 12;\n"
    "    if (__builtin_wvmcc_memory_grow(3, 3) != -1) return 13;\n"
    "    if (__builtin_wvmcc_memory_size(3) != 2) return 14;\n"
    "    if (__builtin_wvmcc_memory_grow(3, 2) != 2) return 15;\n"
    "    if (__builtin_wvmcc_memory_size(3) != 4) return 16;\n"
    "    if (__builtin_wvmcc_memory_size(1) < 1) return 17;\n"
    "    return 0;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libs = " -L " RUNTIME_LIBDIR;
    const std::string maxes = " --max-memory=0:64 --max-memory=3:4";

    std::ofstream("t162.c") << kProgram;
    EXPECT(run(wvmcc + " -ffreestanding" + maxes + " t162.c -o t162_fs.wasm") == 0,
           "freestanding build");
    EXPECT(run(wvmcc + maxes + libs + " t162.c -o t162_ln.wasm") == 0, "linked build");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t162_fs.wasm") == 0, "freestanding: grow, size and the -1 path");
    EXPECT(run(vm + "t162_ln.wasm") == 0, "linked: grow, size and the -1 path");
    // Without the maxima the over-large grows succeed, so the program stops at
    // the first -1 check: the run above depends on --max-memory reaching the
    // module, not on something else failing.
    EXPECT(run(wvmcc + " -ffreestanding t162.c -o t162_nomax.wasm") == 0, "build without max");
    EXPECT(run(vm + "t162_nomax.wasm") == 5, "no maximum: grow past 64 pages succeeds");
#endif

    // Where --max-memory cannot apply, it is an error, not ignored.
    EXPECT(run(wvmcc + " -c --max-memory=3:4 t162.c -o t162.o 2> /dev/null") == 2,
           "--max-memory with -c");
    EXPECT(run(wvmcc + " --max-memory=5:4" + libs + " t162.c -o t162_x.wasm 2> /dev/null") == 1,
           "--max-memory on a memory the linked module lacks");
    EXPECT(run(wvmcc + " -ffreestanding --max-memory=3:0 t162.c -o t162_x.wasm 2> /dev/null") == 1,
           "--max-memory below the start-up size");
    EXPECT(run(wvmcc + " --max-memory=15:4 t162.c 2> /dev/null") == 2, "memidx above 14");
    EXPECT(run(wvmcc + " --max-memory=3 t162.c 2> /dev/null") == 2, "missing page count");
    EXPECT(run(wvmcc + " --max-memory=3:4 --max-memory=3:5 t162.c 2> /dev/null") == 2,
           "memory given two maxima");

    for (const char* f : {"t162.c", "t162_fs.wasm", "t162_ln.wasm", "t162_nomax.wasm",
                          "t162.o", "t162_x.wasm", "a.wasm"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // Growth, size and the -1 path are only checked by running the programs;
    // without wasmvm only the --max-memory error cases ran, so report a skip
    // (CMake's SKIP_RETURN_CODE), not a pass.
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all memory-grow tests passed\n";
    return 0;
#endif
}
