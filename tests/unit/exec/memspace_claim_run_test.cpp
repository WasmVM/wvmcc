// #333: code using wvmcc_memspace(N) claims runs correctly under wasmvm.
//   - every claimed access form (`->`, `p[i].m`, member arrays, bit-fields,
//     compound assignment, whole-struct copy, a memory-1 claim on locals)
//     computes the right result, with and without --check-memory-claims
//   - a wrong claim (a mem[0] object cast to a memory-4 type) silently reads
//     memory 4 by default, and traps with --check-memory-claims
//   - linkable: a TU whose only tie to memory 4 is the claim imports it, so a
//     pointer from another TU's wvmcc_memidx(4) object is read correctly
//   - #337: a memory-0 claim on file-scope and static objects computes the
//     right result, with and without --check-memory-claims, and the check
//     traps on a pointer whose tag is not 0
//   - #336: a scalar typedef claimed for memory 4 (zeroing a block of words,
//     indexing, compound assignment, 16-bit units) computes the right result,
//     with and without --check-memory-claims, and the check traps on a
//     pointer whose tag is not 4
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

// Exit 0 when every claimed access computed what it should.
static const char* kForms =
    "typedef unsigned long long u64;\n"
    "struct __attribute__((wvmcc_memspace(4))) H { u64 a; u64 b; u64 arr[4];"
    " unsigned bf : 5; unsigned bg : 7; };\n"
    "struct __attribute__((wvmcc_memspace(1))) L { u64 a; u64 b; };\n"
    "__attribute__((wvmcc_memidx(4))) struct H g[3];\n"
    "static void fill(struct H *p, u64 k) { p->a = k; p->b = k * 10;"
    " for (int i = 0; i < 4; i++) p->arr[i] = k + i; p->bf = (unsigned)(k & 31); p->bg = 100; }\n"
    "static u64 sum(const struct H *p) { return p->a + p->b + p->arr[0] + p->arr[3] + p->bf + p->bg; }\n"
    "static void bump(struct L *l) { l->a += 5; l->b++; }\n"
    "int main(void) {\n"
    "    for (int i = 0; i < 3; i++) fill(&g[i], (u64)i + 1);\n"
    "    g[2] = g[0];\n"
    "    struct H *p = g;\n"
    "    p[1].b += 7; p[1].arr[2]++; p[1].bf = 9;\n"
    "    u64 t = sum(&g[0]) + sum(&p[1]) + sum(&g[2]);\n"
    "    struct L loc = { 1, 2 };\n"
    "    bump(&loc);\n"
    "    t += loc.a * 1000 + loc.b;\n"
    // g0 = 1+10+1+4+1+100 = 117; g1 = 2+27+2+5+9+100 = 145; g2 = g0; loc = 6, 3
    "    return t == 117 + 145 + 117 + 6003 ? 0 : 1;\n"
    "}\n";

// A mem[0] object reached through a memory-4 claim. Exit 0 would mean the
// read went to mem[0] after all; 7 means it went to memory 4.
static const char* kWrongClaim =
    "typedef unsigned long long u64;\n"
    "struct __attribute__((wvmcc_memspace(4))) H { u64 a; };\n"
    "__attribute__((wvmcc_memidx(4))) u64 anchor;\n"
    "u64 plain[4] = { 11, 22, 33, 44 };\n"
    "static u64 get(struct H *p) { return p->a; }\n"
    "int main(void) { return get((struct H *)(void *)&plain[1]) == 22 ? 0 : 7; }\n";

// #337: memory-0 objects (file-scope and static local) reached through a
// memory-0 claim; the access forms mirror kForms.
static const char* kZeroForms =
    "typedef unsigned long long u64;\n"
    "struct __attribute__((wvmcc_memspace(0))) Z { u64 a; u64 b; u64 arr[4]; unsigned bf : 5; };\n"
    "struct Z g[3];\n"
    "static struct Z *tbl;\n"
    "static void fill(struct Z *p, u64 k) { p->a = k; p->b = k * 10;"
    " for (int i = 0; i < 4; i++) p->arr[i] = k + i; p->bf = (unsigned)(k & 31); }\n"
    "static u64 sum(const struct Z *p) { return p->a + p->b + p->arr[0] + p->arr[3] + p->bf; }\n"
    "static struct Z *one(void) { static struct Z s; s.a = 40; s.b = 2; return &s; }\n"
    "int main(void) {\n"
    "    tbl = g;\n"
    "    for (int i = 0; i < 3; i++) fill(&tbl[i], (u64)i + 1);\n"
    "    tbl[2] = tbl[0];\n"
    "    tbl[1].b += 7; tbl[1].arr[2]++; tbl[1].bf = 9;\n"
    "    struct Z *s = one();\n"
    // g0 = 1+10+1+4+1 = 17; g1 = 2+27+2+5+9 = 45; g2 = g0; s = 42
    "    return sum(&g[0]) + sum(&tbl[1]) + sum(&g[2]) + s->a + s->b == 17 + 45 + 17 + 42 ? 0 : 1;\n"
    "}\n";

// A memory-4 object reached through a memory-0 claim: its tag is 4, so the
// check traps. Without the check the read goes to mem[0] at the same offset.
static const char* kZeroWrong =
    "typedef unsigned long long u64;\n"
    "struct __attribute__((wvmcc_memspace(0))) Z { u64 a; };\n"
    "__attribute__((wvmcc_memidx(4))) u64 far[4] = { 0x5a5a5a5a5a5aULL, 0x5a5a5a5a5a5aULL };\n"
    "static u64 get(struct Z *p) { return p->a; }\n"
    "int main(void) { return get((struct Z *)(void *)&far[1]) == 0x5a5a5a5a5a5aULL ? 7 : 0; }\n";

// #336: heap words and 16-bit units in memory 4, reached through pointers to
// claimed scalar typedefs.
static const char* kScalarForms =
    "typedef unsigned long long u64;\n"
    "typedef unsigned short u16;\n"
    "typedef u64 __attribute__((wvmcc_memspace(4))) W;\n"
    "typedef u16 __attribute__((wvmcc_memspace(4))) U;\n"
    "W heap[16] __attribute__((wvmcc_memidx(4)));\n"
    "U units[8] __attribute__((wvmcc_memidx(4)));\n"
    "static void zero(u64 addr, int n) { W *p = (W *)addr; for (int i = 0; i < n; i++) p[i] = 0; }\n"
    "static u64 hash(const U *s, int n) { u64 h = 0; for (int i = 0; i < n; i++) h = h * 31 + s[i]; return h; }\n"
    "int main(void) {\n"
    "    u64 *raw = (u64 *)heap;\n"
    "    for (int i = 0; i < 16; i++) raw[i] = (u64)i + 100;\n"
    "    zero((u64)(heap + 4), 8);\n"
    "    W *p = heap;\n"
    "    p[1] += 5; *p *= 2; p[15]++;\n"
    "    for (int i = 0; i < 8; i++) units[i] = (u16)(i + 65);\n"
    "    u64 t = 0;\n"
    "    for (int i = 0; i < 16; i++) t += raw[i];\n"
    // 200 + 106 + 102 + 103 + 0*8 + 112 + 113 + 114 + 116 = 966
    "    return t == 966 && hash(units, 3) == (65ULL * 31 + 66) * 31 + 67 ? 0 : 1;\n"
    "}\n";

// A mem[0] word reached through a memory-4 scalar claim: 7 means the read
// went to memory 4 (the default); the check traps instead.
static const char* kScalarWrong =
    "typedef unsigned long long u64;\n"
    "typedef u64 __attribute__((wvmcc_memspace(4))) W;\n"
    "W anchor __attribute__((wvmcc_memidx(4)));\n"
    "u64 plain[4] = { 11, 22, 33, 44 };\n"
    "static u64 get(W *p) { return *p; }\n"
    "int main(void) { return get((W *)&plain[1]) == 22 ? 0 : 7; }\n";

// Linkable: owner.c places the objects; user.c has only the claim.
static const char* kShared =
    "typedef unsigned long long u64;\n"
    "struct __attribute__((wvmcc_memspace(4))) H { u64 a; u64 b; };\n";
static const char* kOwner =
    "__attribute__((wvmcc_memidx(4))) struct H objs[2] = { { 3, 4 }, { 5, 6 } };\n"
    "struct H *obj(int i) { return &objs[i]; }\n";
static const char* kUser =
    "u64 total(struct H *p, int n) { u64 t = 0; for (int i = 0; i < n; i++) t += p[i].a * p[i].b; return t; }\n"
    "void scale(struct H *p) { p->a *= 10; }\n";
static const char* kMain =
    "struct H *obj(int i); u64 total(struct H *p, int n); void scale(struct H *p);\n"
    "int main(void) { scale(obj(1)); return total(obj(0), 2) == 3 * 4 + 50 * 6 ? 0 : 1; }\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string link = " -L " RUNTIME_LIBDIR " -lc";

    write("t333_forms.c", kForms);
    write("t333_wrong.c", kWrongClaim);
    write("t337_zero.c", kZeroForms);
    write("t337_zero_wrong.c", kZeroWrong);
    EXPECT(run(wvmcc + " t337_zero.c" + link + " -o t337_zero.wasm") == 0, "compile memory-0 forms");
    EXPECT(run(wvmcc + " --check-memory-claims t337_zero.c" + link + " -o t337_zero_chk.wasm") == 0,
           "compile memory-0 forms with --check-memory-claims");
    EXPECT(run(wvmcc + " t337_zero_wrong.c" + link + " -o t337_zero_wrong.wasm") == 0,
           "compile memory-0 wrong claim");
    EXPECT(run(wvmcc + " --check-memory-claims t337_zero_wrong.c" + link + " -o t337_zero_wrong_chk.wasm") == 0,
           "compile memory-0 wrong claim with --check-memory-claims");
    write("t336_scalar.c", kScalarForms);
    write("t336_scalar_wrong.c", kScalarWrong);
    EXPECT(run(wvmcc + " t336_scalar.c" + link + " -o t336_scalar.wasm") == 0, "compile scalar forms");
    EXPECT(run(wvmcc + " --check-memory-claims t336_scalar.c" + link + " -o t336_scalar_chk.wasm") == 0,
           "compile scalar forms with --check-memory-claims");
    EXPECT(run(wvmcc + " t336_scalar_wrong.c" + link + " -o t336_scalar_wrong.wasm") == 0,
           "compile scalar wrong claim");
    EXPECT(run(wvmcc + " --check-memory-claims t336_scalar_wrong.c" + link + " -o t336_scalar_wrong_chk.wasm") == 0,
           "compile scalar wrong claim with --check-memory-claims");
    write("t333_owner.c", std::string(kShared) + kOwner);
    write("t333_user.c", std::string(kShared) + kUser);
    write("t333_main.c", std::string(kShared) + kMain);
    EXPECT(run(wvmcc + " t333_forms.c" + link + " -o t333_forms.wasm") == 0, "compile forms");
    EXPECT(run(wvmcc + " --check-memory-claims t333_forms.c" + link + " -o t333_forms_chk.wasm") == 0,
           "compile forms with --check-memory-claims");
    EXPECT(run(wvmcc + " t333_wrong.c" + link + " -o t333_wrong.wasm") == 0, "compile wrong claim");
    EXPECT(run(wvmcc + " --check-memory-claims t333_wrong.c" + link + " -o t333_wrong_chk.wasm") == 0,
           "compile wrong claim with --check-memory-claims");
    for (const char* f : {"t333_owner", "t333_user", "t333_main"})
        EXPECT(run(wvmcc + " -c " + f + ".c -o " + f + ".o") == 0, "-c");
    EXPECT(run(wvmcc + " t333_owner.o t333_user.o t333_main.o" + link + " -o t333_linked.wasm") == 0, "link");
    EXPECT(slurp("t333_user.c").find("wvmcc_memidx") == std::string::npos,
           "user.c reaches memory 4 only through the claim");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t333_forms.wasm") == 0, "claimed access forms compute the right result");
    EXPECT(run(vm + "t333_forms_chk.wasm") == 0, "the same, with the tag check");
    EXPECT(run(vm + "t333_wrong.wasm") == 7, "without the check a wrong claim reads memory 4");
    const int rc = run(vm + "t333_wrong_chk.wasm 2> t333_wrong_chk.err");
    EXPECT(rc != 0 && rc != 7, "with the check a wrong claim stops before the read");
    EXPECT(slurp("t333_wrong_chk.err").find("unreachable") != std::string::npos,
           "the stop is the tag check's trap");
    EXPECT(run(vm + "t333_linked.wasm") == 0, "linkable: the claim alone imports memory 4");
    EXPECT(run(vm + "t337_zero.wasm") == 0, "memory-0 claimed access forms compute the right result");
    EXPECT(run(vm + "t337_zero_chk.wasm") == 0, "the same, with the tag check");
    EXPECT(run(vm + "t337_zero_wrong.wasm") == 0, "without the check a wrong memory-0 claim reads mem[0]");
    const int rz = run(vm + "t337_zero_wrong_chk.wasm 2> t337_zero_wrong_chk.err");
    EXPECT(rz != 0 && rz != 7, "with the check a wrong memory-0 claim stops before the read");
    EXPECT(slurp("t337_zero_wrong_chk.err").find("unreachable") != std::string::npos,
           "the memory-0 stop is the tag check's trap");
    EXPECT(run(vm + "t336_scalar.wasm") == 0, "scalar claimed accesses compute the right result");
    EXPECT(run(vm + "t336_scalar_chk.wasm") == 0, "the same, with the tag check");
    EXPECT(run(vm + "t336_scalar_wrong.wasm") == 7, "without the check a wrong scalar claim reads memory 4");
    const int rs = run(vm + "t336_scalar_wrong_chk.wasm 2> t336_scalar_wrong_chk.err");
    EXPECT(rs != 0 && rs != 7, "with the check a wrong scalar claim stops before the read");
    EXPECT(slurp("t336_scalar_wrong_chk.err").find("unreachable") != std::string::npos,
           "the scalar stop is the tag check's trap");
#endif

    for (const char* f : {"t336_scalar", "t336_scalar_wrong", "t333_forms", "t333_wrong", "t333_owner", "t333_user", "t333_main",
                          "t337_zero", "t337_zero_wrong"})
        std::remove((std::string(f) + ".c").c_str());
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
#ifndef WASMVM_EXE
    std::puts("memspace-claim-run: compiled; wasmvm not found, run checks skipped");
    return 77;
#else
    std::puts("memspace-claim-run: all checks passed");
    return 0;
#endif
}
