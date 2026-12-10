// wvmcc#341: every access through a pointer reads the tag from that pointer,
// not from the address derived from it, so the optimizer's generic passes can
// compute it once. Covered on the issue's two functions, compiled `-c` so they
// are not inlined away:
//   - -O0: each tag shift (`i64.const 60; i64.shr_u`) in `set` and `sum` is
//     applied to the parameter itself (`local.get 0` right before the shift),
//     not to `p + 8` or `a + i*8`;
//   - -O2: `set` computes the tag once for its two stores (common
//     subexpressions), and `sum` computes none inside its loop (loop-invariant
//     code motion);
//   - linked and run, both functions give the right answer for objects in
//     mem[0] and in mem[1] at both levels.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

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

static const char* kFuncs =
    "struct P { long x, y; };\n"
    "void set(struct P *p, long v) { p->x = v; p->y = v + 1; }\n"
    "long sum(long *a, int n) { long s = 0; for (int i = 0; i < n; i++) s += a[i]; return s; }\n";

// Objects in mem[0] (file scope) and mem[1] (locals) through both functions:
// set gives 5+6 and 7+8, sum gives 1+2+3 and 4+5+6+7.
static const char* kMain =
    "struct P { long x, y; };\n"
    "void set(struct P *p, long v);\n"
    "long sum(long *a, int n);\n"
    "struct P g;\n"
    "long ga[3] = {1, 2, 3};\n"
    "int main(void) {\n"
    "    struct P l; long la[4] = {4, 5, 6, 7};\n"
    "    set(&g, 5); set(&l, 7);\n"
    "    return (int)(g.x + g.y + l.x + l.y + sum(ga, 3) + sum(la, 4));\n"
    "}\n";
static constexpr int kExit = 11 + 15 + 6 + 22;

struct Shifts {
    bool found = false;
    int total = 0;
    int ofParam0 = 0;   // the shift's operand is `local.get 0`
    int inLoop = 0;     // inside a `loop`
};

// The tag shifts in function `fn`, by the name section.
static Shifts shiftsIn(const std::string& path, const std::string& fn) {
    Shifts s;
    try {
        std::istringstream in(slurp(path), std::ios::binary);
        WasmVM::WasmModule m = WasmVM::module_decode(in);
        WasmVM::index_t imports = 0;
        for (const auto& imp : m.imports)
            if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++imports;
        for (const auto& [idx, name] : m.names.funcs) {
            if (name != fn || idx < imports || idx - imports >= m.funcs.size()) continue;
            s.found = true;
            const auto& body = m.funcs[idx - imports].body;
            std::vector<bool> isLoop;   // open blocks, innermost last
            int loops = 0;
            for (size_t i = 0; i < body.size(); ++i) {
                const auto op = body[i].opcode;
                if (op == WasmVM::Opcode::Block || op == WasmVM::Opcode::If
                    || op == WasmVM::Opcode::Loop) {
                    isLoop.push_back(op == WasmVM::Opcode::Loop);
                    if (op == WasmVM::Opcode::Loop) ++loops;
                } else if (op == WasmVM::Opcode::End && !isLoop.empty()) {
                    if (isLoop.back()) --loops;
                    isLoop.pop_back();
                }
                if (op != WasmVM::Opcode::I64_shr_u || i < 2) continue;
                if (body[i - 1].opcode != WasmVM::Opcode::I64_const
                    || std::get<WasmVM::WasmInstr::ConstI64>(body[i - 1].imm).value != 60)
                    continue;
                ++s.total;
                if (loops > 0) ++s.inLoop;
                if (body[i - 2].opcode == WasmVM::Opcode::Local_get
                    && std::get<WasmVM::WasmInstr::OneIdx>(body[i - 2].imm).index == 0)
                    ++s.ofParam0;
            }
        }
    } catch (const std::exception& e) {
        std::cerr << path << ": " << e.what() << "\n";
    }
    return s;
}

static void report(const char* what, const Shifts& s) {
    std::cerr << what << ": shifts " << s.total << ", of param 0 " << s.ofParam0
              << ", in a loop " << s.inLoop << "\n";
}

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";
    std::ofstream("t341_f.c") << kFuncs;
    std::ofstream("t341_m.c") << kMain;
    EXPECT(run(wvmcc + " -O0 -c t341_f.c -o t341_f0.o") == 0, "-O0 -c");
    EXPECT(run(wvmcc + " -O2 -c t341_f.c -o t341_f2.o") == 0, "-O2 -c");

    // -O0: the tag comes from the root pointer. Nothing is merged yet.
    {
        const Shifts set0 = shiftsIn("t341_f0.o", "set");
        const Shifts sum0 = shiftsIn("t341_f0.o", "sum");
        EXPECT(set0.found && sum0.found, "-O0: set and sum are in the name section");
        EXPECT(set0.total == 2, "-O0: set tests a tag for each of its two stores");
        EXPECT(set0.ofParam0 == set0.total, "-O0: every tag in set is p's");
        EXPECT(sum0.total == 1, "-O0: sum tests a tag for its one load");
        EXPECT(sum0.ofParam0 == sum0.total, "-O0: the tag in sum is a's");
        if (failures) { report("-O0 set", set0); report("-O0 sum", sum0); }
    }
    // -O2: computed once, and not in the loop.
    {
        const int before = failures;
        const Shifts set2 = shiftsIn("t341_f2.o", "set");
        const Shifts sum2 = shiftsIn("t341_f2.o", "sum");
        EXPECT(set2.found && sum2.found, "-O2: set and sum are in the name section");
        EXPECT(set2.total == 1, "-O2: set computes p's tag once");
        EXPECT(sum2.total == 1, "-O2: sum computes a's tag once");
        EXPECT(sum2.inLoop == 0, "-O2: sum computes no tag inside its loop");
        if (failures != before) { report("-O2 set", set2); report("-O2 sum", sum2); }
    }

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    for (const char* lvl : {"-O0", "-O2"}) {
        const std::string out = std::string("t341") + lvl + ".wasm";
        EXPECT(run(wvmcc + " " + lvl + " t341_f.c t341_m.c" + libc + " -o " + out) == 0,
               (std::string(lvl) + ": link").c_str());
        EXPECT(run(vm + out) == kExit, (std::string(lvl) + ": exits 54").c_str());
        std::remove(out.c_str());
    }
#endif

    for (const char* f : {"t341_f.c", "t341_m.c", "t341_f0.o", "t341_f2.o"}) std::remove(f);
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    constexpr int kSkip = 77;
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return kSkip;
#else
    std::cout << "all root-tag tests passed\n";
    return 0;
#endif
}
