// #347 (A): `&&` / `||` normalize each operand to 0/1 with `i32.const 0;
// i32.ne`. An operand that already yields 0/1 — a comparison, `!`, or a
// nested `&&` / `||` — must not get that pair; any other i32 operand still
// must, or `2 && 4` would not be 1.
//
// The pair leaves no runtime trace when it is redundant, so these cases count
// it in the emitted function body.
#include <iostream>
#include <fstream>
#include <cstdio>
#include <string>
#include <WasmVM.hpp>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "codegen/ModuleCodegen.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;
using namespace wvmcc::codegen;

static int failures = 0;

static WasmVM::WasmModule compile(const std::string& src) {
    const std::string fname = "temp_logical_operand_normalize_test.c";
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
    codegen.setCompileMode(CompileMode::Freestanding);
    auto module = codegen.generate(tu);
    std::remove(fname.c_str());
    return module;
}

// Number of `i32.const 0; i32.ne` pairs in `f`, or -1 when `f`'s body is not
// found (so a compile that produced nothing cannot pass). An unlinked
// freestanding module exports nothing; `f` is the first function, ahead of the
// runtime helpers ModuleCodegen appends (as address_taken_scope_test also
// relies on). Each case's `f` contains a `&&` or `||`, which emits an `if`, so
// a body without one is not `f`.
static int normalizePairs(const WasmVM::WasmModule& m) {
    if (m.funcs.empty()) return -1;
    const auto& body = m.funcs[0].body;
    bool hasIf = false;
    for (const auto& in : body) if (in.opcode == WasmVM::Opcode::If) hasIf = true;
    if (!hasIf) return -1;
    int n = 0;
    for (size_t i = 0; i + 1 < body.size(); ++i) {
        if (body[i].opcode != WasmVM::Opcode::I32_const) continue;
        if (std::get<WasmVM::WasmInstr::ConstI32>(body[i].imm).value != 0) continue;
        if (body[i + 1].opcode == WasmVM::Opcode::I32_ne) ++n;
    }
    return n;
}

static void check(const std::string& what, const std::string& src, int want) {
    int got = normalizePairs(compile(src));
    if (got == want) {
        std::cout << "  ok   " << what << " pairs=" << got << std::endl;
        return;
    }
    std::cout << "  FAIL " << what << " pairs=" << got << " (want " << want << ")" << std::endl;
    ++failures;
}

int main() {
    std::cout << "&& / || skip re-normalizing a 0/1 operand (#347)" << std::endl;

    check("comparisons under &&",
          "int f(int a, int b, int c) { return a < b && b < c; }\n", 0);

    check("! and == under ||",
          "int f(int a, int b) { return !a || a == b; }\n", 0);

    check("nested && under ||",
          "int f(int a, int b, int c) { return (a < b && b < c) || a == c; }\n", 0);

    // Plain int operands are not known to be 0/1 and keep the pair.
    check("plain int operands",
          "int f(int a, int b) { return a && b; }\n", 2);

    if (failures) {
        std::cout << failures << " case(s) failed" << std::endl;
        return 1;
    }
    std::cout << "All logical-operand normalization tests passed!" << std::endl;
    return 0;
}
