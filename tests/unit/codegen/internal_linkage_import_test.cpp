// Issue #149: a name with internal linkage must never become an import.
// An undefined `static` function used to be registered exactly like an
// undefined extern one, so `env.<name>` appeared in the import section —
// giving the name the external visibility `static` exists to deny.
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
    const std::string fname = "temp_internal_linkage_import_test.c";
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
    codegen.setCompileMode(CompileMode::Freestanding);
    out.module = codegen.generate(tu);
    std::remove(fname.c_str());
    return out;
}

static bool hasImport(const WasmVM::WasmModule& m, const std::string& name) {
    for (const auto& imp : m.imports) {
        if (imp.name == name) return true;
    }
    return false;
}

int main() {
    // Positive control for the harness itself: an undefined function with
    // *external* linkage legitimately becomes a host import, and this test can
    // see it. Without this, "no import found" below would also be the result
    // of looking in the wrong place.
    {
        auto c = compile(
            "void helper(void);\n"
            "__attribute__((export_name(\"entry\"))) void entry(void){ helper(); }\n");
        if (c.hasError) { std::cerr << "extern control should compile\n"; return 2; }
        if (!hasImport(c.module, "helper")) {
            std::cerr << "extern undefined function should be imported\n"; return 3;
        }
    }

    // An unused undefined static declaration: 6.9p3 does not apply (it is not
    // used), so there is no diagnostic — but it must not reach the imports.
    {
        auto c = compile(
            "static void helper(void);\n"
            "__attribute__((export_name(\"entry\"))) void entry(void){ }\n");
        if (c.hasError) { std::cerr << "unused static decl should compile\n"; return 4; }
        if (hasImport(c.module, "helper")) {
            std::cerr << "static name leaked into the import section\n"; return 5;
        }
    }

    // 6.9p3 excludes a `sizeof` operand from "used in an expression", so this
    // stays legal — and still must not import. It also pins that the symbol
    // keeps its type: dropping the declaration outright made this fail with
    // "cannot determine operand type of sizeof".
    {
        auto c = compile(
            "static void helper(void);\n"
            "__attribute__((export_name(\"entry\"))) unsigned long entry(void)"
            "{ return sizeof(&helper); }\n");
        if (c.hasError) { std::cerr << "sizeof(&static) should compile\n"; return 6; }
        if (hasImport(c.module, "helper")) {
            std::cerr << "static name leaked into imports via sizeof\n"; return 7;
        }
    }

    // A defined static function is an ordinary internal function: no import,
    // and the module still exports its caller.
    {
        auto c = compile(
            "static void helper(void){ }\n"
            "__attribute__((export_name(\"entry\"))) void entry(void){ helper(); }\n");
        if (c.hasError) { std::cerr << "defined static should compile\n"; return 8; }
        if (hasImport(c.module, "helper")) {
            std::cerr << "defined static function should not be imported\n"; return 9;
        }
    }

    std::cout << "internal-linkage-import-test: OK" << std::endl;
    return 0;
}
