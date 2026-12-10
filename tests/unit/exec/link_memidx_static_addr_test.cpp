// #251: a static pointer initialized with the address of an object placed in
// memory N (__attribute__((wvmcc_memidx(N))), N in 2..14) carries the tag N in
// its high nibble, as the run-time `&obj` does (docs/codegen.md, tagged-pointer
// model); before, it held the untagged offset, so a dereference read mem[0].
// Each row compares a static pointer with the run-time address and reads
// through it. Rows: `&obj`, array decay, `&a[k]`, `&s.m`, `a + k`, file-scope
// and block-scope statics, and objects another TU defines (annotated extern).
// Controls: a mem[0] object and a function pointer (tag 15).
//
// Two builds of the same rows:
// - one translation unit (the externs name the TU's own definitions);
// - three objects compiled with -c and linked with the definitions TU first,
//   so the pointer TU's data is rebased by the linker (reloc.DATAPTR) and the
//   extern rows are filled in from the definitions TU (reloc.DATASYM).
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

static const char* kCommon = "struct S { int a, b; };\n";

// Objects the pointer TU names through annotated externs. Linked first in the
// -c build, with mem[0] data ahead of everything, so the other TU's data lands
// at a nonzero offset.
static const char* kDefs =
    "char pad0[100] = {1};\n"
    "int __attribute__((wvmcc_memidx(2))) d2 = 71;\n"
    "int __attribute__((wvmcc_memidx(2))) da2[4] = {81, 82, 83, 84};\n"
    "struct S __attribute__((wvmcc_memidx(3))) ds3 = {91, 92};\n";

// check() returns 0, or the row whose pointer differs from the run-time
// address (n) or reads the wrong value (100 + n).
static const char* kPtrs =
    "int __attribute__((wvmcc_memidx(2))) m2 = 5;\n"
    "int __attribute__((wvmcc_memidx(2))) a2[4] = {1, 2, 3, 4};\n"
    "struct S __attribute__((wvmcc_memidx(3))) s3 = {3, 4};\n"
    "int m0 = 9;\n"
    "static int f(void) { return 11; }\n"
    "extern int __attribute__((wvmcc_memidx(2))) d2;\n"
    "extern int __attribute__((wvmcc_memidx(2))) da2[];\n"
    "extern struct S __attribute__((wvmcc_memidx(3))) ds3;\n"
    "int *p1 = &m2, *p2 = a2, *p3 = &a2[2], *p4 = &s3.b, *p5 = a2 + 1;\n"
    "static int *p6 = &m2;\n"
    "int *e1 = &d2, *e2 = da2, *e3 = &da2[3], *e4 = &ds3.b;\n"
    "int *c1 = &m0;\n"
    "int (*c2)(void) = f;\n"
    "#define CK(n, p, q, v) do { if ((p) != (q)) return (n); \\\n"
    "                             if (*(p) != (v)) return 100 + (n); } while (0)\n"
    "int check(void) {\n"
    "    static int *b1 = &a2[1];\n"
    "    static int *b2 = &d2;\n"
    "    CK(1, p1, &m2, 5); CK(2, p2, a2, 1); CK(3, p3, &a2[2], 3);\n"
    "    CK(4, p4, &s3.b, 4); CK(5, p5, a2 + 1, 2); CK(6, p6, &m2, 5);\n"
    "    CK(7, b1, &a2[1], 2); CK(8, b2, &d2, 71);\n"
    "    CK(11, e1, &d2, 71); CK(12, e2, da2, 81); CK(13, e3, &da2[3], 84);\n"
    "    CK(14, e4, &ds3.b, 92);\n"
    "    CK(21, c1, &m0, 9);\n"
    "    if (c2 != f || c2() != 11) return 22;\n"
    "    return 0;\n"
    "}\n";

static const char* kMain =
    "int check(void);\n"
    "int main(void) { return check(); }\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";

    std::ofstream("t251_one.c") << kCommon << kDefs << kPtrs << kMain;
    std::ofstream("t251_defs.c") << kCommon << kDefs;
    std::ofstream("t251_ptrs.c") << kCommon << kPtrs;
    std::ofstream("t251_main.c") << kMain;

    EXPECT(run(wvmcc + " t251_one.c" + libc + " -o t251_one.wasm") == 0,
           "build the one-TU program");
    for (const char* f : {"t251_defs", "t251_ptrs", "t251_main"})
        EXPECT(run(wvmcc + " -c " + f + ".c -o " + f + ".o") == 0, "-c");
    EXPECT(run(wvmcc + " t251_defs.o t251_ptrs.o t251_main.o" + libc
               + " -o t251_objs.wasm") == 0, "link the objects");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    int rc = run(vm + "t251_one.wasm");
    if (rc != 0) std::fprintf(stderr, "one TU: row %d\n", rc);
    EXPECT(rc == 0, "one TU: every static pointer carries its memory's tag");
    rc = run(vm + "t251_objs.wasm");
    if (rc != 0) std::fprintf(stderr, "objects: row %d\n", rc);
    EXPECT(rc == 0, "objects (reloc.DATAPTR, reloc.DATASYM): every static pointer carries its memory's tag");
#endif

    for (const char* f : {"t251_one.c", "t251_defs.c", "t251_ptrs.c", "t251_main.c",
                          "t251_defs.o", "t251_ptrs.o", "t251_main.o", "t251_one.wasm",
                          "t251_objs.wasm"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // The pointers are only checked by running the programs. Without wasmvm
    // nothing was checked, so report a skip (CMake's SKIP_RETURN_CODE).
    constexpr int kSkip = 77;
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return kSkip;
#else
    std::cout << "all link-memidx-static-addr tests passed\n";
    return 0;
#endif
}
