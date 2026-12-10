// #153: a TU dispatches an opaque dereference only over the memories it
// imports — mem[0], mem[1] and mem[2..N] for the highest wvmcc_memidx(N) it
// declares. A pointer whose nibble is above that bound used to fall through to
// mem[0] and read or write the same offset there, silently. It traps now; with
// a wvmcc_memidx(3) declaration in the dereferencing TU it reaches mem[3].
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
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

static void write(const std::string& path, const std::string& text) {
    std::ofstream(path) << text;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path);
    std::stringstream buf;
    buf << f.rdbuf();
    return buf.str();
}

// owner.c knows mem[3]; the deref TU is given nibble-3 pointers to 0x100.
static const char* kOwner =
    "__attribute__((wvmcc_memidx(3))) unsigned long long anchor[1];\n"
    "static unsigned long long tag(unsigned long long raw, unsigned long long n)"
    "{ return raw | (n << 60); }\n"
    "unsigned long long slot_ptr(void){ return tag(0x100ull, 3ull); }\n"
    "unsigned long long read_mem(unsigned long long n)"
    "{ return *(unsigned long long*)tag(0x100ull, n); }\n"
    "void write_mem(unsigned long long n, unsigned long long v)"
    "{ *(unsigned long long*)tag(0x100ull, n) = v; }\n";

static const char* kDeref =
    "unsigned long long read_there(unsigned long long p)"
    "{ return *(unsigned long long*)p; }\n"
    "void write_there(unsigned long long p, unsigned long long v)"
    "{ *(unsigned long long*)p = v; }\n";

// Exit 0 when both the load and the store reached mem[3]; 30 / 31 when one of
// them hit mem[0] instead.
static const char* kMain =
    "unsigned long long slot_ptr(void); unsigned long long read_mem(unsigned long long n);\n"
    "void write_mem(unsigned long long n, unsigned long long v);\n"
    "unsigned long long read_there(unsigned long long p);\n"
    "void write_there(unsigned long long p, unsigned long long v);\n"
    "int main(void){\n"
    "    write_mem(0ull, 0xA0ull); write_mem(3ull, 0xA3ull);\n"
    "    unsigned long long v = read_there(slot_ptr());\n"
    "    if(v == 0xA0ull) return 30;\n"
    "    write_there(slot_ptr(), 0x42ull);\n"
    "    if(read_mem(0ull) == 0x42ull) return 31;\n"
    "    return (v == 0xA3ull && read_mem(3ull) == 0x42ull) ? 0 : 39;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string link = " -L " RUNTIME_LIBDIR " -lc";

    write("t153_owner.c", kOwner);
    write("t153_deref.c", kDeref);
    write("t153_deref_annot.c",
          std::string("extern unsigned long long __attribute__((wvmcc_memidx(3))) anchor[1];\n")
          + kDeref);
    write("t153_main.c", kMain);
    for (const char* f : {"t153_owner", "t153_deref", "t153_deref_annot", "t153_main"}) {
        EXPECT(run(wvmcc + " -c " + f + ".c -o " + f + ".o") == 0, "-c");
    }
    EXPECT(run(wvmcc + " t153_owner.o t153_deref.o t153_main.o" + link
               + " -o t153.wasm") == 0, "link without the declaration");
    EXPECT(run(wvmcc + " t153_owner.o t153_deref_annot.o t153_main.o" + link
               + " -o t153_annot.wasm") == 0, "link with the declaration");

#ifdef WASMVM_EXE
    // Without the declaration the dereferencing TU's bound is 1: the load
    // traps instead of reading mem[0] (exit 30). wasmvm exits 255 for any
    // error, so the trap is identified by its message.
    {
        const int rc = run(std::string("'") + WASMVM_EXE + "' t153.wasm 2> t153.err");
        EXPECT(rc != 0 && rc != 30 && rc != 31, "nibble above the bound does not reach mem[0]");
        EXPECT(slurp("t153.err").find("unreachable") != std::string::npos,
               "nibble above the bound traps");
    }
    // With it the bound is 3 and both accesses reach mem[3].
    EXPECT(run(std::string("'") + WASMVM_EXE + "' t153_annot.wasm") == 0,
           "declared bound: load and store reach mem[3]");
#endif

    for (const char* f : {"t153_owner.c", "t153_deref.c", "t153_deref_annot.c", "t153_main.c",
                          "t153_owner.o", "t153_deref.o", "t153_deref_annot.o", "t153_main.o",
                          "t153.wasm", "t153_annot.wasm", "t153.err"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // Both behaviour checks run the programs; without wasmvm they did not run,
    // so report a skip (CMake's SKIP_RETURN_CODE), not a pass.
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all link-memidx-bound tests passed\n";
    return 0;
#endif
}
