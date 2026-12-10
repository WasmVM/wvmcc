// #155: an early `return` used to restore the shadow stack pointer by the
// frame size allocated so far in source order. Frame space laid out after the
// return — the temporaries of a struct returned or passed by value — was never
// given back on that path, so every call that took it leaked. Each return now
// restores the function's full frame.
//
// The program reads the shadow stack pointer as the address of a fresh local,
// and exits non-zero when it moved across a call that took an early return.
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

// Exit 10 / 11 when the early return in after_only / partly_before leaked,
// 12 when a return that is not early did; 20-22 when a result is wrong.
static const char* kProgram =
    "struct dd { double hi; double lo; };\n"
    "static struct dd mk(double h) { struct dd r; r.hi = h; r.lo = 0; return r; }\n"
    "static double consume(struct dd a) { return a.hi; }\n"
    // The whole frame is laid out after the early return.
    "double after_only(double x) { if (x > 0) { return x + 1; } return consume(mk(x)); }\n"
    // `t` is laid out before the early return, the call temporaries after it.
    "double partly_before(double x) {\n"
    "    struct dd t; if (x > 0) { return x + 1; } t = mk(x); return consume(t);\n"
    "}\n"
    "static unsigned long long sp_probe(void) { int here; return (unsigned long long)&here; }\n"
    "int main(void) {\n"
    "    unsigned long long base = sp_probe();\n"
    "    if (after_only(2.0) != 3.0) return 20;\n"
    "    if (sp_probe() != base) return 10;\n"
    "    if (partly_before(2.0) != 3.0) return 21;\n"
    "    if (sp_probe() != base) return 11;\n"
    "    if (after_only(-2.0) != -2.0 || partly_before(-2.0) != -2.0) return 22;\n"
    "    if (sp_probe() != base) return 12;\n"
    "    return 0;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;

    std::ofstream("t155.c") << kProgram;
    EXPECT(run(wvmcc + " -isystem " RUNTIME_INCDIR " t155.c -L " RUNTIME_LIBDIR
               " -lc -o t155.wasm") == 0, "compile and link");

#ifdef WASMVM_EXE
    EXPECT(run(std::string("'") + WASMVM_EXE + "' t155.wasm") == 0,
           "every return restores the full shadow-stack frame");
#endif

    for (const char* f : {"t155.c", "t155.wasm"}) std::remove(f);
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // The frame is only checked by running the program; without wasmvm that
    // check did not run, so report a skip (CMake's SKIP_RETURN_CODE), not a pass.
    std::cout << "SKIP: run check (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all early-return-frame tests passed\n";
    return 0;
#endif
}
