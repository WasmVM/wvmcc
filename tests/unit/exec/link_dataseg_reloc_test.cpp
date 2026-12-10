// #164: an address constant stored in a data segment (`static int *p = &x;`,
// array decay, a string literal, a function designator) must be rebased when
// its TU arrives as a separately compiled object that is not first in the
// link. The merge already rebases these sites for a TU compiled in the same
// invocation; an object file has to carry them (reloc.DATAPTR / reloc.DATAFP)
// for the linker to see them. Both object paths are covered: a .o named on the
// command line, and an archive member pulled through -l. #170 adds the address
// of a file-scope compound literal (whole, member, element) to the pointer TU,
// and #171 an object initialized with nested designators (`.in.p = &x`).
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

// Linked ahead of the pointer TU: it owns mem[0] data and a funcref-table slot,
// so the pointer TU's data and table slots both land at a nonzero offset.
static const char* kPad =
    "static char pad[100] = {1};\n"
    "static int padf(void) { return 5; }\n"
    "char *pad_data(void) { return pad; }\n"
    "int (*pad_fn(void))(void) { return padf; }\n";

static const char* kPtrs =
    "static int x = 42;\n"
    "static int arr[3] = {7, 8, 9};\n"
    "static int f(void) { return 11; }\n"
    "static int *p_addr = &x;\n"                 // &x
    "static int *p_decay = arr;\n"               // array decay
    "static const char *p_str = \"lit\";\n"      // string literal
    "static int (*p_fn)(void) = f;\n"            // function designator
    // #170: the address of a file-scope compound literal, of a member of one,
    // and of an element of one. The element literal's values are distinctive
    // so the test can count how many copies of it the object holds.
    "struct Q { int a, b; };\n"
    "static struct Q *p_cl = &(struct Q){ 21, 22 };\n"
    "static int *p_clm = &(struct Q){ 23, 24 }.b;\n"
    "static int *p_cle = &(int[]){ 0x170A1, 0x170A2, 0x170A3 }[1];\n"
    "int get_addr(void) { return *p_addr; }\n"
    "int get_decay(void) { return p_decay[2]; }\n"
    "int get_str(void) { return p_str[1]; }\n"
    "int get_fn(void) { return p_fn(); }\n"
    "int get_cl(void) { return p_cl ? p_cl->b : -1; }\n"
    "int get_clm(void) { return p_clm ? *p_clm : -1; }\n"
    "int get_cle(void) { return p_cle ? *p_cle : -1; }\n"
    // #171: nested designators in a static initializer, one of them setting an
    // address constant inside a nested member (its relocation site sits at the
    // nested member's offset within the object).
    "struct NI { int x; int *p; };\n"
    "struct NO { int a; struct NI in; int arr[3]; };\n"
    "static struct NO p_nest = { .in.p = &x, .arr[2] = 31, .a = 30 };\n"
    "int get_nest(void) {\n"
    "    if (p_nest.a != 30 || p_nest.arr[2] != 31 || p_nest.in.x != 0) return 1;\n"
    "    return (p_nest.in.p && *p_nest.in.p == 42) ? 0 : 2;\n"
    "}\n";

// Exit 0 when every pointer reached its object; otherwise which one did not.
static const char* kMain =
    "char *pad_data(void); int (*pad_fn(void))(void);\n"
    "int get_addr(void); int get_decay(void); int get_str(void); int get_fn(void);\n"
    "int get_cl(void); int get_clm(void); int get_cle(void); int get_nest(void);\n"
    "int main(void) {\n"
    "    if (pad_data()[0] != 1 || pad_fn()() != 5) return 10;\n"
    "    if (get_addr() != 42) return 1;\n"
    "    if (get_decay() != 9) return 2;\n"
    "    if (get_str() != 'i') return 3;\n"
    "    if (get_fn() != 11) return 4;\n"
    "    if (get_cl() != 22) return 5;\n"
    "    if (get_clm() != 24) return 6;\n"
    "    if (get_cle() != 0x170A2) return 7;\n"
    "    if (get_nest() != 0) return 8;\n"
    "    return 0;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";

    std::ofstream("t164_pad.c") << kPad;
    std::ofstream("t164_ptrs.c") << kPtrs;
    std::ofstream("t164_main.c") << kMain;
    for (const char* f : {"t164_pad", "t164_ptrs", "t164_main"}) {
        EXPECT(run(wvmcc + " -c " + f + ".c -o " + f + ".o") == 0, "-c");
    }

    // #170: `&(int[]){…}[1]` materializes its literal once — one copy of its
    // bytes (0x170A1, 0x170A2, 0x170A3 as little-endian i32) in the object.
    {
        std::ifstream obj("t164_ptrs.o", std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(obj)),
                                std::istreambuf_iterator<char>());
        const unsigned char lit[] = {0xA1, 0x70, 0x01, 0x00, 0xA2, 0x70, 0x01, 0x00,
                                     0xA3, 0x70, 0x01, 0x00};
        const std::string needle(reinterpret_cast<const char*>(lit), sizeof lit);
        int copies = 0;
        for (size_t at = bytes.find(needle); at != std::string::npos;
             at = bytes.find(needle, at + 1))
            ++copies;
        if (copies != 1) std::fprintf(stderr, "compound literal copies in t164_ptrs.o: %d\n", copies);
        EXPECT(copies == 1, "the element's compound literal is emitted exactly once");
    }

    // .o on the command line, pointer TU second.
    EXPECT(run(wvmcc + " t164_pad.o t164_ptrs.o t164_main.o" + libc
               + " -o t164_obj.wasm") == 0, "link objects");
    // Archive member pulled after the other two have been merged.
    EXPECT(run(std::string("'") + WASMVM_AR_EXE + "' create libt164.a t164_ptrs.o") == 0,
           "archive the pointer TU");
    EXPECT(run(wvmcc + " t164_main.o t164_pad.o -L . -lt164" + libc
               + " -o t164_ar.wasm") == 0, "link through -l");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t164_obj.wasm") == 0, ".o second: every data-segment pointer is rebased");
    EXPECT(run(vm + "t164_ar.wasm") == 0, "archive member: every data-segment pointer is rebased");
#endif

    for (const char* f : {"t164_pad.c", "t164_ptrs.c", "t164_main.c", "t164_pad.o",
                          "t164_ptrs.o", "t164_main.o", "libt164.a", "t164_obj.wasm",
                          "t164_ar.wasm"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // The pointers are only checked by running the programs. Without wasmvm
    // nothing was checked, so report a skip (kSkip, CMake's SKIP_RETURN_CODE)
    // rather than a pass.
    constexpr int kSkip = 77;
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return kSkip;
#else
    std::cout << "all link-dataseg-reloc tests passed\n";
    return 0;
#endif
}
