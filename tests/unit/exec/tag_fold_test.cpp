// wvmcc#340: a tagged dereference of an address in the function's own frame
// folds to one access. wvmcc declares mem[1] with address_bound 2^60, so the
// optimizer knows a frame address is below 2^60 and its tag after `| 1<<60`
// is 1. Covered on the issue's sample (set inlined into main, p in main's
// frame), linked from source and from a `-c` object:
//   - main stores to no memory, with no tag test left: no `i64.const 60;
//     i64.shr_u` and no `unreachable` (the two mem[1] stores the fold leaves
//     are removed by the memory passes that O2 runs again after
//     constant-propagation, optimizations#17);
//   - the program exits 7.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include <WasmVM.hpp>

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

static const char* kSample =
    "struct P { long x, y; };\n"
    "static void set(struct P *p, long v) { p->x = v; p->y = v + 1; }\n"
    "int main(void) { struct P p; set(&p, 3); return (int)(p.x + p.y); }\n";

struct Counts {
    bool found = false;
    int stores1 = 0;      // stores to mem[1]
    int storesOther = 0;  // stores to any other memory
    int tagShifts = 0;    // i64.const 60 followed by i64.shr_u
    int unreachables = 0;
};

// What main's body holds, by the name section.
static Counts countMain(const std::string& path) {
    Counts c;
    try {
        std::istringstream in(slurp(path), std::ios::binary);
        WasmVM::WasmModule m = WasmVM::module_decode(in);
        WasmVM::index_t imports = 0;
        for (const auto& imp : m.imports)
            if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++imports;
        for (const auto& [idx, name] : m.names.funcs) {
            if (name != "main" || idx < imports || idx - imports >= m.funcs.size()) continue;
            c.found = true;
            const auto& body = m.funcs[idx - imports].body;
            for (size_t i = 0; i < body.size(); ++i) {
                const auto op = body[i].opcode;
                if (op == WasmVM::Opcode::Unreachable) ++c.unreachables;
                if (op == WasmVM::Opcode::I64_shr_u && i > 0 &&
                    body[i - 1].opcode == WasmVM::Opcode::I64_const &&
                    std::get<WasmVM::WasmInstr::ConstI64>(body[i - 1].imm).value == 60)
                    ++c.tagShifts;
                if (op < WasmVM::Opcode::I32_store || op > WasmVM::Opcode::I64_store32) continue;
                if (const auto* ma = std::get_if<WasmVM::WasmInstr::MemArg>(&body[i].imm))
                    (ma->memidx == 1 ? c.stores1 : c.storesOther)++;
            }
        }
    } catch (const std::exception& e) {
        std::cerr << path << ": " << e.what() << "\n";
    }
    return c;
}

static void check(const std::string& path, const char* how) {
    const Counts c = countMain(path);
    const std::string w = std::string(how) + ": ";
    EXPECT(c.found, (w + "main is in the name section").c_str());
    EXPECT(c.stores1 == 0, (w + "main keeps no mem[1] store").c_str());
    EXPECT(c.storesOther == 0, (w + "main stores to no other memory").c_str());
    EXPECT(c.tagShifts == 0, (w + "no tag shift is left in main").c_str());
    EXPECT(c.unreachables == 0, (w + "no unreachable is left in main").c_str());
    if (failures)
        std::cerr << how << ": mem[1] stores " << c.stores1 << ", other stores " << c.storesOther
                  << ", tag shifts " << c.tagShifts << ", unreachable " << c.unreachables << "\n";
}

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";
    std::ofstream("t340.c") << kSample;
    EXPECT(run(wvmcc + " -O2 t340.c" + libc + " -o t340_src.wasm") == 0, "link from source");
    EXPECT(run(wvmcc + " -O2 -c t340.c -o t340.o") == 0, "-c");
    EXPECT(run(wvmcc + " -O2 t340.o" + libc + " -o t340_obj.wasm") == 0, "link the object");
    check("t340_src.wasm", "from source");
    check("t340_obj.wasm", "from the object");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t340_src.wasm") == 7, "from source: exits 7");
    EXPECT(run(vm + "t340_obj.wasm") == 7, "from the object: exits 7");
#endif

    for (const char* f : {"t340.c", "t340.o", "t340_src.wasm", "t340_obj.wasm"}) std::remove(f);
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    constexpr int kSkip = 77;
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return kSkip;
#else
    std::cout << "all tag-fold tests passed\n";
    return 0;
#endif
}
