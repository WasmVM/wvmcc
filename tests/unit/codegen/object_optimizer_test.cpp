// optimizations#6: `wvmcc -c` runs the wasm optimizer on the object and keeps
// its relocations pointing at what they name (codegen/ObjectOptimizer.hpp).
//
// Compiles a TU that has every kind of relocation wvmcc writes, plus a static
// function nothing uses, and checks that after optimizeObject():
//   - the module validates and the unused static function is gone;
//   - every relocation still sits where the linker looks for it, and none
//     of the kinds the TU had is lost;
//   - the -v function names follow the renumbered functions.
// checkRelocationSites() is checked to fail on a broken site, so its "no
// error" above is a verdict and not a check that cannot fail.
#include <cstdio>
#include <fstream>
#include <optional>
#include <set>
#include <string>

#include <WasmVM.hpp>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "codegen/ModuleCodegen.hpp"
#include "codegen/ObjectOptimizer.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;
using namespace wvmcc::codegen;

static int failures = 0;
#define EXPECT(cond, msg)                                                     \
    do {                                                                      \
        if (!(cond)) { std::fprintf(stderr, "FAIL: %s (%s:%d)\n", msg,        \
                                    __FILE__, __LINE__); ++failures; }        \
    } while (0)

static const char* const kSource =
    "extern int ext;\n"
    "int *pext = &ext;\n"                    // reloc.DATASYM
    "static int local_obj;\n"
    "int *plocal = &local_obj;\n"            // reloc.DATAPTR
    "static int helper(void) { return 7; }\n"
    "int (*fp)(void) = helper;\n"            // reloc.DATAFP
    "static int unused_static(void) { return 99; }\n"
    "void take(const char *p);\n"
    "int use(void) {\n"
    "    take(\"hello\");\n"                  // reloc.CODE
    "    int (*g)(void) = helper;\n"         // reloc.FUNCPTR
    "    return g();\n"
    "}\n";

struct Counts {
    std::size_t code, funcPtr, dataPtr, dataFuncPtr, dataSym;
};

static Counts countsOf(const ModuleCodegen& cg) {
    return {cg.getRelocations().size(), cg.getFuncPtrRelocs().size(),
            cg.getDataSegDataRelocs().size(), cg.getDataSegFuncPtrRelocs().size(),
            cg.getDataSegSymRelocs().size()};
}

static std::set<std::string> namesOf(const ModuleCodegen& cg) {
    std::set<std::string> names;
    for (const auto& [index, info] : cg.getCodeFuncInfo()) names.insert(info.name);
    return names;
}

int main() {
    const std::string fname = "tmp_object_optimizer.c";
    { std::ofstream(fname) << kSource; }
    Preprocessor pp;
    pp.open(fname);
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    ModuleCodegen cg(sem);
    cg.setCompileMode(CompileMode::Linkable);
    WasmVM::WasmModule module = cg.generate(tu);
    std::remove(fname.c_str());

    EXPECT(!WasmVM::module_validate(module), "the object validates before optimization");
    const Counts before = countsOf(cg);
    EXPECT(before.code >= 1, "fixture: a reloc.CODE site");
    EXPECT(before.funcPtr >= 1, "fixture: a reloc.FUNCPTR site");
    EXPECT(before.dataPtr >= 1, "fixture: a reloc.DATAPTR site");
    EXPECT(before.dataFuncPtr >= 1, "fixture: a reloc.DATAFP site");
    EXPECT(before.dataSym >= 1, "fixture: a reloc.DATASYM site");
    EXPECT(!checkRelocationSites(module, cg), "every site is in place before optimization");
    EXPECT(namesOf(cg).count("unused_static") == 1, "fixture: the unused static function exists");
    const std::size_t funcsBefore = module.funcs.size();

    const std::optional<std::string> error = optimizeObject(module, cg, WasmVM::Opt::Level::O2);
    if (error) std::fprintf(stderr, "optimizeObject: %s\n", error->c_str());
    EXPECT(!error, "optimizeObject succeeds");
    EXPECT(!WasmVM::module_validate(module), "the object validates after optimization");
    EXPECT(module.funcs.size() < funcsBefore, "a function was removed");
    EXPECT(!checkRelocationSites(module, cg), "every site is in place after optimization");

    const Counts after = countsOf(cg);
    EXPECT(after.code >= 1, "reloc.CODE kept");
    EXPECT(after.funcPtr >= 1, "reloc.FUNCPTR kept");
    EXPECT(after.dataPtr == before.dataPtr, "reloc.DATAPTR kept");
    EXPECT(after.dataFuncPtr == before.dataFuncPtr, "reloc.DATAFP kept");
    EXPECT(after.dataSym == before.dataSym, "reloc.DATASYM kept");
    EXPECT(cg.getDataSegSymRelocs().at(0).name == "ext", "reloc.DATASYM keeps its name");

    const std::set<std::string> names = namesOf(cg);
    EXPECT(names.count("unused_static") == 0, "the removed function has no name");
    EXPECT(names.count("use") == 1 && names.count("helper") == 1, "the kept functions keep theirs");
    for (const auto& [index, info] : cg.getCodeFuncInfo()) {
        EXPECT(index < module.funcs.size(), "every name belongs to a function that exists");
    }

    // checkRelocationSites can fail: a code site moved off its i64.const ...
    {
        WasmVM::WasmModule broken = module;
        const auto& r = cg.getRelocations().at(0);
        broken.funcs.at(r.codeFuncIdx).body.at(r.instrIdx) = WasmVM::WasmInstr(WasmVM::Instr::Nop());
        EXPECT(checkRelocationSites(broken, cg).has_value(),
               "a code site off its i64.const is reported");
    }
    // ... and a data site without 8 bytes behind it.
    {
        WasmVM::WasmModule broken = module;
        const auto& r = cg.getDataSegDataRelocs().at(0);
        broken.datas.at(r.dataIndex).init.resize(r.byteOffset + 7);
        EXPECT(checkRelocationSites(broken, cg).has_value(),
               "a data site with fewer than 8 bytes is reported");
    }

    if (failures == 0) std::printf("object-optimizer: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
