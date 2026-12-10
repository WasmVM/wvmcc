// #162: __builtin_wvmcc_memory_size(N) / __builtin_wvmcc_memory_grow(N, delta)
// lower to memory.size / memory.grow on memory N. This test inspects the
// emitted module; tests/unit/exec/memory_grow_test.cpp runs it under wasmvm.
//
//   - each builtin emits its instruction with N as the immediate
//   - a builtin on N >= 2 declares memory N by itself: freestanding defines it,
//     linkable imports env.__memory_N
//   - a non-constant index, an index above 14, and growing mem[1] are errors;
//     measuring mem[1] is not
//   - setMemoryMaxPages sets a freestanding memory's maximum, and rejects a
//     memory the module does not have
#include <iostream>
#include <fstream>
#include <cstdio>
#include <WasmVM.hpp>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "codegen/ModuleCodegen.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;
using namespace wvmcc::codegen;

struct CompileResult {
    WasmVM::WasmModule module;
    std::vector<wvmcc::Diagnostic> diags;
};

static CompileResult compileMode(const std::string& src, CompileMode mode,
                                 const std::map<uint32_t, uint64_t>& maxPages = {}) {
    const std::string fname = "temp_memory_builtin_test.c";
    {
        std::ofstream ofs(fname);
        ofs << src;
    }
    Preprocessor pp;
    pp.open(fname);
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    ModuleCodegen codegen(sem);
    codegen.setCompileMode(mode);
    codegen.setMemoryMaxPages(maxPages);
    auto module = codegen.generate(tu);
    std::remove(fname.c_str());
    return {std::move(module), codegen.getDiagnostics()};
}

static bool hasError(const std::vector<wvmcc::Diagnostic>& diags) {
    for (const auto& d : diags) {
        if (d.severity == wvmcc::Diagnostic::Severity::Error) return true;
    }
    return false;
}

// True if some function body has `op` with memory immediate `memidx`.
static bool hasMemInstr(const WasmVM::WasmModule& m, WasmVM::Opcode::opcode_t op,
                        WasmVM::index_t memidx) {
    for (const auto& f : m.funcs) {
        for (const auto& instr : f.body) {
            if (instr.opcode != op) continue;
            auto* oi = std::get_if<WasmVM::WasmInstr::OneIdx>(&instr.imm);
            if (oi && oi->index == memidx) return true;
        }
    }
    return false;
}

static bool importsEnvMemory(const WasmVM::WasmModule& m, const std::string& name) {
    for (const auto& imp : m.imports) {
        if (imp.module == "env" && imp.name == name &&
            std::holds_alternative<WasmVM::MemType>(imp.desc)) return true;
    }
    return false;
}

int main() {
    namespace Op = WasmVM::Opcode;
    const std::string kUse =
        "long a(void){ return __builtin_wvmcc_memory_size(0); }\n"
        "long b(unsigned long n){ return __builtin_wvmcc_memory_grow(0, n); }\n"
        "long c(void){ return __builtin_wvmcc_memory_size(3); }\n"
        "long d(void){ return __builtin_wvmcc_memory_grow(3, 1); }\n"
        "void e(void){ __builtin_wvmcc_memory_grow(3, 1); }\n"; // value discarded

    // Freestanding: instructions emitted, mem[3] defined by the builtin alone.
    {
        auto r = compileMode(kUse, CompileMode::Freestanding);
        if (hasError(r.diags)) { std::cerr << "unexpected diagnostic\n"; return 2; }
        if (r.module.mems.size() != 4) {
            std::cerr << "expected 4 memories, got " << r.module.mems.size() << "\n"; return 3;
        }
        if (!hasMemInstr(r.module, Op::Memory_size, 0) || !hasMemInstr(r.module, Op::Memory_grow, 0)) {
            std::cerr << "expected memory.size/grow on mem[0]\n"; return 4;
        }
        if (!hasMemInstr(r.module, Op::Memory_size, 3) || !hasMemInstr(r.module, Op::Memory_grow, 3)) {
            std::cerr << "expected memory.size/grow on mem[3]\n"; return 5;
        }
        if (auto err = WasmVM::module_validate(r.module)) {
            std::cerr << "module does not validate: " << err->what() << "\n"; return 6;
        }
        if (r.module.mems[3].max.has_value()) {
            std::cerr << "no --max-memory given, yet mem[3] has a maximum\n"; return 7;
        }
    }

    // Linkable: the TU imports env.__memory_3 for the builtin.
    {
        auto r = compileMode(kUse, CompileMode::Linkable);
        if (hasError(r.diags)) { std::cerr << "unexpected linkable diagnostic\n"; return 8; }
        if (!importsEnvMemory(r.module, "__memory_2") || !importsEnvMemory(r.module, "__memory_3")) {
            std::cerr << "linkable mode must import env.__memory_2/3\n"; return 9;
        }
        if (!hasMemInstr(r.module, Op::Memory_grow, 3)) {
            std::cerr << "expected memory.grow on mem[3] in linkable mode\n"; return 10;
        }
    }

    // Rejected uses.
    struct Bad { const char* src; int code; };
    const Bad bad[] = {
        {"long f(int k){ return __builtin_wvmcc_memory_size(k); }\n", 11},      // not constant
        {"long f(void){ return __builtin_wvmcc_memory_size(15); }\n", 12},      // out of range
        {"long f(void){ return __builtin_wvmcc_memory_grow(-1, 1); }\n", 13},   // out of range
        {"long f(void){ return __builtin_wvmcc_memory_grow(1, 1); }\n", 14},    // shadow stack
        {"long f(void){ return __builtin_wvmcc_memory_grow(0); }\n", 15},       // arity
    };
    for (const auto& b : bad) {
        auto r = compileMode(b.src, CompileMode::Freestanding);
        if (!hasError(r.diags)) { std::cerr << "expected a diagnostic for: " << b.src; return b.code; }
    }

    // Measuring the shadow stack is allowed.
    {
        auto r = compileMode("long f(void){ return __builtin_wvmcc_memory_size(1); }\n",
                             CompileMode::Freestanding);
        if (hasError(r.diags) || !hasMemInstr(r.module, Op::Memory_size, 1)) {
            std::cerr << "memory_size(1) should compile to memory.size 1\n"; return 16;
        }
    }

    // --max-memory, freestanding: applied to an existing memory, rejected for
    // a missing one.
    {
        auto r = compileMode(kUse, CompileMode::Freestanding, {{3, 4}});
        if (hasError(r.diags)) { std::cerr << "unexpected --max-memory diagnostic\n"; return 17; }
        if (!r.module.mems[3].max.has_value() || *r.module.mems[3].max != 4) {
            std::cerr << "mem[3] should have max 4\n"; return 18;
        }
        auto r2 = compileMode(kUse, CompileMode::Freestanding, {{5, 4}});
        if (!hasError(r2.diags)) { std::cerr << "expected a diagnostic for a missing memory\n"; return 19; }
    }

    std::cout << "memory_builtin_test passed\n";
    return 0;
}
