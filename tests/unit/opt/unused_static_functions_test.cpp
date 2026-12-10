// #314: the unused static function removal pass removes a `static` function
// definition, with its prototypes, when nothing in the translation unit refers
// to it, and keeps it when anything does.
//
// Each case parses a source and runs Semantic on it, as the driver does
// before the passes.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "opt/PassManager.hpp"
#include "opt/UnusedStaticFunctions.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int failures = 0;
static void check(bool ok, const std::string &what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// Parses `src` and runs Semantic on it; null (and a failure) on any error.
static TranslationUnitPtr parse(const std::string &src) {
    const std::string fname = "temp_unused_static_functions.c";
    std::ofstream(fname) << src;
    Preprocessor pp;
    if (!pp.open(fname)) { check(false, "cannot open " + fname); return nullptr; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    std::remove(fname.c_str());
    bool ok = true;
    for (const auto &d : parser.getDiagnostics()) {
        if (d.severity != Diagnostic::Severity::Error) continue;
        std::cerr << "error in test source: " << d.message << "\n";
        ok = false;
    }
    check(ok, "test source does not compile");
    return ok ? tu : nullptr;
}

static std::string nameOf(const DeclaratorPtr &d) {
    for (DeclaratorPtr cur = d; cur;) {
        if (cur->kind == Declarator::Kind::Identifier) return cur->id.name;
        if (!cur->inner) break;
        cur = *cur->inner;
    }
    return "";
}

// What is left at file scope: "def f" for a definition, "decl f" for a
// declaration.
static std::set<std::string> fileScope(const TranslationUnit &tu) {
    std::set<std::string> out;
    for (const auto &ext : tu.externals) {
        if (auto *f = std::get_if<FunctionDefPtr>(&ext->decl))
            out.insert("def " + nameOf((*f)->declarator));
        else if (auto *d = std::get_if<DeclarationPtr>(&ext->decl))
            out.insert("decl " + nameOf((*d)->declarator));
    }
    return out;
}

static std::string show(const std::set<std::string> &s) {
    std::string r = "{";
    for (const auto &x : s) r += " [" + x + "]";
    return r + " }";
}

// Runs the pass under a PassManager (so a removal that leaves another
// function unreferenced is followed up) and compares what is left.
static void expect(const std::string &what, const std::string &src,
                   const std::set<std::string> &left, bool changed) {
    auto tu = parse(src);
    if (!tu) { check(false, what + ": no translation unit"); return; }
    wvmcc::opt::PassManager pm;
    pm.add(std::make_unique<wvmcc::opt::UnusedStaticFunctionRemoval>());
    bool did = pm.run(*tu);
    auto got = fileScope(*tu);
    check(got == left, what + ": left " + show(got) + ", expected " + show(left));
    check(did == changed, what + ": reported changed=" + std::to_string(did));
}

int main() {
    expect("unreferenced static definition is removed",
           "static int f(void) { return 1; }\n"
           "int g(void) { return 2; }\n",
           {"def g"}, true);

    expect("its prototypes are removed with it",
           "static int f(void);\n"
           "static int f(void);\n"
           "static int f(void) { return 1; }\n"
           "int g(void) { return 2; }\n",
           {"def g"}, true);

    expect("a called static function is kept",
           "static int f(void) { return 1; }\n"
           "int g(void) { return f(); }\n",
           {"def f", "def g"}, false);

    expect("a static function whose address is taken is kept",
           "static int f(void) { return 1; }\n"
           "int g(void) { int (*p)(void) = &f; return p != 0; }\n",
           {"def f", "def g"}, false);

    expect("a static function named in a file-scope initializer is kept",
           "static int f(void) { return 1; }\n"
           "int (*p)(void) = f;\n",
           {"def f", "decl p"}, false);

    expect("a reference in an unevaluated operand keeps it",
           "static int f(void) { return 1; }\n"
           "unsigned long g(void) { return sizeof(&f); }\n",
           {"def f", "def g"}, false);

    expect("a function left unreferenced by a removal goes next round",
           "static int h(void) { return 1; }\n"
           "static int f(void) { return h(); }\n"
           "int g(void) { return 2; }\n",
           {"def g"}, true);

    expect("a function that only calls itself is kept",
           "static int f(int n) { return n ? f(n - 1) : 0; }\n"
           "int g(void) { return 2; }\n",
           {"def f", "def g"}, false);

    expect("a function without static is kept",
           "int f(void) { return 1; }\n",
           {"def f"}, false);

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
