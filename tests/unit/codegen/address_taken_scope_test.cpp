// #122: which objects get a shadow-stack slot is a question about *objects*,
// not about names. A function may declare several `c`s in sibling blocks and
// take the address of only one of them; the others belong in Wasm locals.
//
// This is a pessimization, not a wrong answer, so it leaves no runtime trace —
// the program computes the same thing either way. It shows up structurally, in
// the shadow-stack frame the prologue reserves:
//
//     global.get 0        ;; __stack_pointer
//     local.tee <fp>
//     i64.const <frameSize>
//     i64.add             ;; the frame's end (the stack grows upward, #300)
//
// so that constant is what these cases assert. A function with no address-taken
// object at all emits no prologue and reserves nothing.
//
// The companion runtime gate for the opposite failure — an object that needed a
// slot and did not get one, which *is* a wrong answer — is the conformance row
// LANG-6.5.3.2-07 (#123).
#include <iostream>
#include <fstream>
#include <cstdio>
#include <optional>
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
    const std::string fname = "temp_address_taken_scope_test.c";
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

// The frame size reserved by the shadow-stack prologue of the function at
// `funcIdx`, or 0 when the function has no prologue (nothing needed a slot).
// The prologue is the only place a `global.get` is immediately followed by a
// `local.tee`, an `i64.const` and an `i64.add` (#300).
static std::int64_t frameSize(const WasmVM::WasmModule& m, size_t funcIdx) {
    if (funcIdx >= m.funcs.size()) return -1;
    const auto& body = m.funcs[funcIdx].body;
    for (size_t i = 0; i + 3 < body.size(); ++i) {
        if (body[i].opcode != WasmVM::Opcode::Global_get) continue;
        if (body[i + 1].opcode != WasmVM::Opcode::Local_tee) continue;
        if (body[i + 2].opcode != WasmVM::Opcode::I64_const) continue;
        if (body[i + 3].opcode != WasmVM::Opcode::I64_add) continue;
        return std::get<WasmVM::WasmInstr::ConstI64>(body[i + 2].imm).value;
    }
    return 0;
}

static void check(const std::string& what, std::int64_t got, std::int64_t want) {
    if (got == want) {
        std::cout << "  ok   " << what << " frame=" << got << std::endl;
        return;
    }
    std::cout << "  FAIL " << what << " frame=" << got << " (want " << want << ")" << std::endl;
    ++failures;
}

int main() {
    std::cout << "address-taken analysis is scoped (#122)" << std::endl;

    // Two sibling blocks, same name, only the first address-taken. One slot.
    check("sibling blocks reuse a name",
          frameSize(compile(
              "void sink(long *p);\n"
              "long f(void) {\n"
              "    { long c; c = 3; sink(&c); }\n"
              "    { long c; c = 4; return c; }\n"
              "}\n"), 0),
          8);

    // The same program with the second variable renamed must cost the same —
    // this is the comparison the name-keyed analysis got wrong (it reserved 16).
    check("distinct names, same shape",
          frameSize(compile(
              "void sink(long *p);\n"
              "long f(void) {\n"
              "    { long c; c = 3; sink(&c); }\n"
              "    { long d; d = 4; return d; }\n"
              "}\n"), 0),
          8);

    // A local shadowing an address-taken outer object of the same name is a
    // different object and needs no slot of its own.
    check("inner shadow of an address-taken name",
          frameSize(compile(
              "void sink(long *p);\n"
              "long f(void) {\n"
              "    long c; c = 3; sink(&c);\n"
              "    { long c; c = 4; return c; }\n"
              "}\n"), 0),
          8);

    // Both address-taken: two slots. Guards against the fix over-narrowing
    // into the #123 direction, where a needed slot goes missing.
    check("both address-taken",
          frameSize(compile(
              "void sink(long *p);\n"
              "long f(void) {\n"
              "    { long c; c = 3; sink(&c); }\n"
              "    { long c; c = 4; sink(&c); return c; }\n"
              "}\n"), 0),
          16);

    // Nothing address-taken: no prologue at all.
    check("no address taken",
          frameSize(compile(
              "long f(void) {\n"
              "    { long c; c = 3; (void)c; }\n"
              "    { long c; c = 4; return c; }\n"
              "}\n"), 0),
          0);

    // A parameter whose address is taken gets a slot (#123); one that merely
    // shares a name with an address-taken local does not.
    check("address-taken parameter",
          frameSize(compile(
              "void sink(long *p);\n"
              "long f(long q) { sink(&q); return q; }\n"), 0),
          8);
    check("parameter shadowed by an address-taken local",
          frameSize(compile(
              "void sink(long *p);\n"
              "long f(long q) {\n"
              "    { long q; q = 4; sink(&q); }\n"
              "    return q;\n"
              "}\n"), 0),
          8);

    if (failures) {
        std::cout << failures << " check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "all checks passed" << std::endl;
    return 0;
}
