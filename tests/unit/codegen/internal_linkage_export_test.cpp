// Issue #151: a file-scope `static` object must not be exported. In linkable
// mode every file-scope object definition got an exported address-global so
// that other TUs' `extern` references could resolve to it — `static` ones
// included, although internal linkage (6.2.2p3) means no other TU may name
// them. Two TUs that each defined `static int count;` then failed to link on
// a duplicate export name.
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

struct Compiled {
    WasmVM::WasmModule module;
    bool hasError = false;
};

static Compiled compile(const std::string& src) {
    const std::string fname = "temp_internal_linkage_export_test.c";
    {
        std::ofstream ofs(fname);
        ofs << src;
    }
    Compiled out;
    Preprocessor pp;
    pp.open(fname);
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    for (const auto& d : parser.getDiagnosticsRef()) {
        if (d.severity == Diagnostic::Severity::Error) out.hasError = true;
    }
    ModuleCodegen codegen(sem);
    codegen.setCompileMode(CompileMode::Linkable);
    out.module = codegen.generate(tu);
    std::remove(fname.c_str());
    return out;
}

static const WasmVM::WasmExport* findExport(const WasmVM::WasmModule& m,
                                            const std::string& name) {
    for (const auto& ex : m.exports) {
        if (ex.name == name) return &ex;
    }
    return nullptr;
}

int main() {
    // Positive control for the harness itself: a file-scope object with
    // *external* linkage is exported as an address-global, and this test can
    // see it. Without this, "no export found" below would also be the result
    // of looking in the wrong place or compiling in the wrong mode.
    {
        auto c = compile(
            "int e_obj = 2;\n"
            "int e_fn(void){ return e_obj; }\n");
        if (c.hasError) { std::cerr << "extern control should compile\n"; return 2; }
        const auto* ex = findExport(c.module, "e_obj");
        if (!ex || ex->desc != WasmVM::WasmExport::DescType::global) {
            std::cerr << "external-linkage object should be exported as a global\n";
            return 3;
        }
    }

    // The reported case: a used, defined `static` object next to an external
    // one. The external object keeps its export; the static one gets none.
    {
        auto c = compile(
            "static int s_obj = 1;\n"
            "int e_obj = 2;\n"
            "int e_fn(void){ return e_obj + s_obj; }\n");
        if (c.hasError) { std::cerr << "static object should compile\n"; return 4; }
        if (findExport(c.module, "s_obj")) {
            std::cerr << "static object leaked into the export section\n"; return 5;
        }
        if (!findExport(c.module, "e_obj")) {
            std::cerr << "external object lost its export next to a static one\n";
            return 6;
        }
    }

    std::cout << "internal-linkage-export-test: OK" << std::endl;
    return 0;
}
