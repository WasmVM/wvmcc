// Issue #40: ModuleCodegen auto-injects sys_proc imports and emits a start
// wrapper for `main`. This test compiles small programs and checks the resulting
// WasmModule structure (imports, start, exports, validation).
#include <cstdint>
#include <iostream>
#include <fstream>
#include <cstdio>
#include <WasmVM.hpp>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "codegen/ModuleCodegen.hpp"
#include "instr_check.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;
using namespace wvmcc::codegen;

static WasmVM::WasmModule compile(const std::string& src, const std::string& fname) {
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
    // This test exercises M1's freestanding start-wrapper synthesis; force
    // the mode explicitly so the M2-D linkable default doesn't change the
    // observed import layout.
    codegen.setCompileMode(CompileMode::Freestanding);
    auto m = codegen.generate(tu);
    std::remove(fname.c_str());
    return m;
}

static int test_no_main_no_injection() {
    auto m = compile("int unused(int x) { return x + 1; }\n",
                     "temp_start_wrapper_no_main.c");
    // Without main, no sys_proc imports should be injected and no start section.
    if (!m.imports.empty()) {
        std::cerr << "expected no imports, got " << m.imports.size() << "\n";
        return 1;
    }
    if (m.start.has_value()) {
        std::cerr << "expected no start section\n"; return 2;
    }
    if (auto err = WasmVM::module_validate(m)) {
        std::cerr << "validation: " << err->what() << "\n"; return 3;
    }
    return 0;
}

static int test_main_void() {
    auto m = compile("int main(void) { return 7; }\n",
                     "temp_start_wrapper_main_void.c");
    // Four sys_proc imports at the front (argc, argv_len, argv, exit).
    if (m.imports.size() != 4) {
        std::cerr << "expected 4 imports, got " << m.imports.size() << "\n";
        return 1;
    }
    const char* expectedNames[4] = {"argc", "argv_len", "argv", "exit"};
    for (int i = 0; i < 4; ++i) {
        if (m.imports[i].module != "sys_proc") return 10 + i;
        if (m.imports[i].name != expectedNames[i]) {
            std::cerr << "import " << i << " name=" << m.imports[i].name << "\n";
            return 20 + i;
        }
    }
    // Start section points at the wrapper (the function after `main`).
    if (!m.start.has_value()) { std::cerr << "no start\n"; return 30; }
    auto wrapperIdx = (size_t)*m.start;
    if (wrapperIdx != m.imports.size() + m.funcs.size() - 1) {
        std::cerr << "wrong start idx: " << wrapperIdx << "\n"; return 31;
    }
    // main is exported by name with index = imports.size() (first user func).
    bool foundMain = false;
    for (const auto& ex : m.exports) {
        if (ex.name == "main" && ex.desc == WasmVM::WasmExport::DescType::func) {
            if (ex.index != (WasmVM::index_t)m.imports.size()) {
                std::cerr << "main export idx=" << ex.index << "\n"; return 32;
            }
            foundMain = true;
            break;
        }
    }
    if (!foundMain) { std::cerr << "no main export\n"; return 33; }
    // The wrapper itself: type should be () -> ().
    const auto& wrapperFunc = m.funcs.back();
    const auto& wrapperType = m.types[wrapperFunc.typeidx].func();
    if (!wrapperType.params.empty()) return 40;
    if (!wrapperType.results.empty()) return 41;
    if (auto err = WasmVM::module_validate(m)) {
        std::cerr << "validation failed: " << err->what() << "\n"; return 50;
    }
    return 0;
}

static int test_main_argv_funcType() {
    auto m = compile("int main(int argc, char **argv) { return argc - 1; }\n",
                     "temp_start_wrapper_main_argv.c");
    if (m.imports.size() != 4) return 1;
    if (!m.start.has_value()) return 2;
    // main is defined as the first user function at index = imports.size()
    auto mainIdx = m.imports.size();
    // Look up its FuncType — should be (i32, i64) -> i32.
    const auto& mainFunc = m.funcs[0];
    const auto& mainType = m.types[mainFunc.typeidx].func();
    if (mainType.params.size() != 2) {
        std::cerr << "main params=" << mainType.params.size() << "\n"; return 3;
    }
    if (mainType.params[0] != WasmVM::ValueType::i32) return 4;
    if (mainType.params[1] != WasmVM::ValueType::i64) return 5;
    if (mainType.results.size() != 1 || mainType.results[0] != WasmVM::ValueType::i32) return 6;
    // Wrapper has 6 locals (argc:i32, i:i32, len:i32, argv_base:i64, end:i64,
    // str:i64): #300 lays argv out upward and reserves each end first.
    const auto& wrapperFunc = m.funcs.back();
    if (wrapperFunc.locals.size() != 6) {
        std::cerr << "wrapper locals=" << wrapperFunc.locals.size() << "\n"; return 7;
    }
    if (wrapperFunc.locals[0] != WasmVM::ValueType::i32) return 8;
    if (wrapperFunc.locals[3] != WasmVM::ValueType::i64) return 9;
    if (wrapperFunc.locals[4] != WasmVM::ValueType::i64) return 11;
    if (wrapperFunc.locals[5] != WasmVM::ValueType::i64) return 12;
    if (auto err = WasmVM::module_validate(m)) {
        std::cerr << "validation: " << err->what() << "\n"; return 10;
    }
    (void)mainIdx;
    return 0;
}

static int test_user_extern_after_sys_proc() {
    // A user-declared sys_proc import should still appear (after the four
    // auto-injected ones), with module/name driven by attributes.
    auto m = compile(
        "extern int __attribute__((import_module(\"sys_proc\"), "
        "import_name(\"argc\"))) my_argc(void);\n"
        "int main(void) { return my_argc(); }\n",
        "temp_start_wrapper_user_argc.c");
    if (m.imports.size() != 5) {
        std::cerr << "expected 5 imports, got " << m.imports.size() << "\n";
        return 1;
    }
    if (m.imports[0].name != "argc") return 2; // injected
    if (m.imports[4].module != "sys_proc" || m.imports[4].name != "argc") return 3;
    if (auto err = WasmVM::module_validate(m)) {
        std::cerr << "validation: " << err->what() << "\n"; return 4;
    }
    return 0;
}

// #298: the grow helper refuses an end past 2^60, the first offset a tagged
// pointer cannot name, so SP stays below it and SP + n cannot wrap. A run
// cannot tell this cap apart (a maximum, or the engine, refuses such a grow
// too), so the helper's body is checked: it starts
//   local.get 0; i64.const 2^60; i64.gt_u; if; unreachable; end
static int test_stack_grow_limit() {
    using namespace instrcheck;
    namespace Op = WasmVM::Opcode;
    auto m = compile("int main(void) { volatile int x = 1; int *p = (int *)&x; return *p - 1; }\n",
                     "temp_start_wrapper_stack_grow.c");
    int found = 0;
    for (const auto& f : m.funcs) {
        const auto& b = f.body;
        if (b.size() < 6) continue;
        auto arg = asOneIdx(b[0], Op::Local_get);
        auto lim = asI64Const(b[1]);
        if (!arg || arg->index != 0 || !lim || !is(b[2], Op::I64_gt_u) ||
            !is(b[3], Op::If) || !is(b[4], Op::Unreachable)) continue;
        // The only other function here, main, does not start this way.
        ++found;
        if ((uint64_t)lim->value != ((uint64_t)1 << 60)) {
            std::cerr << "grow helper limit is " << (uint64_t)lim->value << ", expected 2^60\n";
            return 1;
        }
    }
    if (found != 1) {
        std::cerr << "expected one grow helper, found " << found << "\n";
        return 2;
    }
    return 0;
}

#define RUN(fn) do { int r = fn(); if (r) { std::cerr << #fn " failed (" << r << ")\n"; return r; } std::cout << #fn " passed\n"; } while (0)

int main() {
    RUN(test_no_main_no_injection);
    RUN(test_main_void);
    RUN(test_main_argv_funcType);
    RUN(test_user_extern_after_sys_proc);
    RUN(test_stack_grow_limit);
    std::cout << "start_wrapper_test passed\n";
    return 0;
}
