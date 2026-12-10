#include <cstdint>
#include <iostream>
#include <vector>
#include <string>
#include <fstream>
#include <optional>
#include <map>
#include <cstdlib>
#include <algorithm>
#include <filesystem>

#include <WasmVM.hpp>
#include <WasmVM/opt.hpp>

#ifndef WVMCC_DEFAULT_OPT_LEVEL
#error "WVMCC_DEFAULT_OPT_LEVEL (O0, Os or O2) is set by CMakeLists.txt"
#endif
#include "../pp/Preprocessor.hpp"
#include "../parser/Lexer.hpp"
#include "../parser/ASTPrinter.hpp"
#include "../parser/AST.hpp"
#include "../parser/Parser.hpp"
#include "../parser/Semantic.hpp"
#include "../codegen/ModuleCodegen.hpp"
#include "../opt/PassManager.hpp"
#include "../codegen/ObjectOptimizer.hpp"
#include "../codegen/RelocSection.hpp"
#include "../link/Linker.hpp"
#include "../link/ArchiveReader.hpp"
#include "Sysroot.hpp"

// Injected by CMake from project(wvmcc VERSION …); fallback for non-CMake builds.
#ifndef WVMCC_VERSION
#define WVMCC_VERSION "unknown"
#endif

static bool write_module_to_file(const WasmVM::WasmModule& module,
                                 const std::string& path,
                                 const wvmcc::codegen::ModuleCodegen* cg = nullptr,
                                 const std::vector<wvmcc::link::SignatureRecord>* linkedSignatures = nullptr) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) {
        std::cerr << "error: cannot open output file: " << path << std::endl;
        return false;
    }
    WasmVM::module_encode(module, ofs);
    // M2-E: append linking / reloc.CODE custom sections in linkable mode.
    if (cg && cg->getCompileMode() == wvmcc::codegen::CompileMode::Linkable) {
        wvmcc::codegen::appendRelocSections(ofs, *cg);
        wvmcc::codegen::appendLinkOnlyExportsSection(ofs, *cg);
        wvmcc::codegen::appendDataAlignSection(ofs, *cg);
        wvmcc::codegen::appendFramesSection(ofs, *cg);   // #344
    }
    // The signatures section goes in every kind of output -- object, freestanding module or
    // linked module -- so a binding generator reads whichever it is given.
    if (cg) wvmcc::codegen::appendSignaturesSection(ofs, cg->getSignatures());
    if (linkedSignatures) wvmcc::codegen::appendSignaturesSection(ofs, *linkedSignatures);
    ofs.flush();
    return true;
}

// #339: the name section as it is written. -s / --strip-names leaves it out;
// otherwise a module that is not a -c object is named after its output file,
// without the extension (`a.wasm` -> `a`). An object has no module name.
static void finishNames(WasmVM::WasmModule& module, const std::string& outFile,
                        bool isObject, bool strip) {
    if (strip) {
        module.names = WasmVM::WasmNames{};
        return;
    }
    if (!isObject) module.names.module = std::filesystem::path(outFile).stem().string();
}

// #309: the -v code-size report, written to stderr once `outPath` is on disk.
// With `cg` (a single translation unit: -c, -ffreestanding) every defined
// function gets a line; a linked module gets the total only, since it carries
// no names for functions that are not exported. The byte count is the size of
// the output file, so for -c it includes the reloc / linking sections.
static void printCodeStats(const WasmVM::WasmModule& module,
                           const std::string& outPath,
                           const wvmcc::codegen::ModuleCodegen* cg) {
    size_t totalInstrs = 0;
    for (size_t i = 0; i < module.funcs.size(); ++i) {
        const size_t n = module.funcs[i].body.size();
        totalInstrs += n;
        if (!cg) continue;
        std::cerr << "stats: func[" << i << "]";
        const auto& info = cg->getCodeFuncInfo();
        auto it = info.find(i);
        if (it != info.end() && !it->second.name.empty()) {
            std::cerr << " " << it->second.name;
        }
        std::cerr << ": " << n << " instrs\n";
    }
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(outPath, ec);
    std::cerr << "stats: total: " << module.funcs.size() << " functions, "
              << totalInstrs << " instrs, ";
    if (ec) std::cerr << "? bytes\n";
    else std::cerr << bytes << " bytes\n";
}

struct CommandLineArgs {
    std::string outPath;
    // All non-flag inputs in command-line order. May mix `.c` sources (compiled
    // to in-memory modules) and `.o`/`.wasm` objects (loaded as link inputs).
    std::vector<std::string> inputPaths;
    std::vector<std::string> includePaths;       // -I
    std::vector<std::string> systemIncludePaths; // -isystem
    std::vector<std::string> libraryPaths;       // -L
    std::vector<std::string> linkLibraries;      // -l<name>
    std::optional<std::string> sysrootFlag;      // --sysroot=<path>
    std::string mapPath;                         // --map=<path>
    std::vector<std::string> importModules;      // --import-module=<a,b>
    std::map<uint32_t, uint64_t> maxMemoryPages; // --max-memory=<memidx>:<pages>
    std::vector<std::pair<bool, std::string>> macroDefs; // -D/-U in order ({isDefine, text})
    bool dumpAst = false;
    bool preprocessOnly = false; // -E
    bool compileOnly = false;    // -c
    bool freestanding = false;   // -ffreestanding
    bool checkMemoryClaims = false; // --check-memory-claims (#333)
    bool noStdLib = false;       // -nostdlib
    bool verbose = false;        // -v
    bool stripNames = false;     // -s, --strip-names (#339)
    // -O0 / -Os / -O2, the last one given wins (#310, optimizations#10). The
    // default is the build's WVMCC_DEFAULT_OPT_LEVEL (CMakeLists.txt).
    WasmVM::Opt::Level optLevel = WasmVM::Opt::Level::WVMCC_DEFAULT_OPT_LEVEL;
    bool optimize() const { return optLevel != WasmVM::Opt::Level::O0; }
};

void showHelp() {
    std::cout << "Usage: wvmcc [options] <input>\n"
                 "\n"
                 "Options:\n"
                 "  -o <file>       Write output wasm to <file> (default: a.wasm)\n"
                 "  -c              Compile only — emit a linkable .wasm object, no link\n"
                 "  -E              Run preprocessor only and write output to stdout\n"
                 "  -D<name>[=<value>]  Define a macro before the first line (`-D <spec>` ok;\n"
                 "                  no value means 1; `-D'F(x)=…'` defines a function-like macro)\n"
                 "  -U<name>        Undefine a macro (also: -U <name>); -D/-U apply in order\n"
                 "  -I <path>       Add header search path (can repeat; attached `-I<path>` ok)\n"
                 "  -isystem <dir>  Add system header search path (between -I and sysroot)\n"
                 "  -L <dir>        Add archive search path for -l\n"
                 "  -l<name>        Link `lib<name>.a` from -L or <sysroot>/lib (multiple ok)\n"
                 "  -nostdlib       Skip default libc linking and crt0 injection\n"
                 "  -ffreestanding  Emit a self-contained module (no linker step)\n"
                 "  -O0             Do not optimize: no AST passes and no wasm optimizer\n"
                 "  -Os             Optimize for size: AST passes, wasm optimizer at Os\n"
                 "  -O2             Optimize for speed: AST passes, wasm optimizer at O2\n"
                 "                  (the default; the last -O option given wins)\n"
                 "  -v              Verbose mode (link phase boundaries and code-size\n"
                 "                  statistics to stderr)\n"
                 "  -s, --strip-names  Leave out the name section (function, local,\n"
                 "                  global, memory, tag and data names), written by default\n"
                 "  --map=<path>    Write a linker map file describing the linked binary\n"
                 "  --import-module=<a,b>  Accept imports from these host modules as\n"
                 "                  satisfied at instantiation (repeatable, comma-separated;\n"
                 "                  in addition to the built-in sys_proc, sys_fs)\n"
                 "  --max-memory=<memidx>:<pages>  Declare a maximum size for linear\n"
                 "                  memory <memidx> (0..14), in 64 KiB pages; memory.grow\n"
                 "                  past it returns -1. Repeatable, one per memory; memories\n"
                 "                  without one have no maximum. Not valid with -c\n"
                 "  --check-memory-claims  Trap when a pointer to a wvmcc_memspace(N)\n"
                 "                  struct or union does not point into memory N (debug aid;\n"
                 "                  off by default, which emits no check)\n"
                 "  --sysroot=<dir> Override sysroot path (also: --sysroot <dir>)\n"
                 "                  Resolved in order: --sysroot > WVMCC_SYSROOT >\n"
                 "                  dirname(argv[0])/../share/wvmcc\n"
                 "  --ast           Dump a simple AST (XML) to stdout\n"
                 "  --version       Print the wvmcc version and exit\n"
                 "  -h, --help      Show this help\n"
              << std::endl;
}

bool parseIncludePath(int& i, int argc, char** argv, std::vector<std::string>& includePaths) {
    std::string arg = argv[i];
    if (arg == "-I") {
        if (i + 1 < argc) {
            includePaths.push_back(argv[++i]);
            return true;
        }
        std::cerr << "error: -I requires a path\n";
        return false;
    }
    if (arg.rfind("-I", 0) == 0 && arg.size() > 2) {
        includePaths.push_back(arg.substr(2));
        return true;
    }
    return false;
}

bool parseOutputPath(int& i, int argc, char** argv, std::string& outPath) {
    if (i + 1 < argc) {
        outPath = argv[++i];
        return true;
    }
    return false;
}

int parseCommandLine(int argc, char** argv, CommandLineArgs& args) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            showHelp();
            return 0;
        }
        if (arg == "--version") {
            std::cout << "wvmcc " << WVMCC_VERSION << std::endl;
            return 0;
        }
        if (arg == "--ast") {
            args.dumpAst = true;
            continue;
        }
        if (arg == "-E") {
            args.preprocessOnly = true;
            continue;
        }
        if (arg == "-c") {
            args.compileOnly = true;
            continue;
        }
        if (arg == "-ffreestanding") {
            args.freestanding = true;
            continue;
        }
        if (arg == "-nostdlib") {
            args.noStdLib = true;
            continue;
        }
        if (arg == "-v") {
            args.verbose = true;
            continue;
        }
        if (arg == "-s" || arg == "--strip-names") {
            args.stripNames = true;
            continue;
        }
        if (arg == "-O0") {
            args.optLevel = WasmVM::Opt::Level::O0;
            continue;
        }
        if (arg == "-Os") {
            args.optLevel = WasmVM::Opt::Level::Os;
            continue;
        }
        if (arg == "-O2") {
            args.optLevel = WasmVM::Opt::Level::O2;
            continue;
        }
        if (arg.rfind("--map=", 0) == 0) {
            args.mapPath = arg.substr(std::string("--map=").size());
            continue;
        }
        // --import-module=<a,b,...> or --import-module <a,b,...>: extend the
        // host-import allow-list. Repeatable; each occurrence may carry
        // a comma-separated list, so `--import-module=a,b` and
        // `--import-module=a --import-module=b` are equivalent.
        {
            std::string list;
            bool matched = false;
            if (arg.rfind("--import-module=", 0) == 0) {
                list = arg.substr(std::string("--import-module=").size());
                matched = true;
            } else if (arg == "--import-module") {
                if (i + 1 < argc) {
                    list = argv[++i];
                    matched = true;
                } else {
                    std::cerr << "error: --import-module requires a module name\n";
                    return 2;
                }
            }
            if (matched) {
                std::size_t start = 0;
                while (start <= list.size()) {
                    std::size_t comma = list.find(',', start);
                    std::string name = list.substr(
                        start, comma == std::string::npos ? std::string::npos : comma - start);
                    if (!name.empty()) {
                        args.importModules.push_back(name);
                    }
                    if (comma == std::string::npos) break;
                    start = comma + 1;
                }
                continue;
            }
        }
        // #333: --check-memory-claims.
        if (arg == "--check-memory-claims") {
            args.checkMemoryClaims = true;
            continue;
        }
        // #162: --max-memory=<memidx>:<pages>. Validated here; whether memory
        // <memidx> exists, and whether its start-up size fits, is checked
        // where the memories are defined (codegen or the linker's crt0).
        if (arg.rfind("--max-memory=", 0) == 0) {
            const std::string spec = arg.substr(std::string("--max-memory=").size());
            const std::size_t colon = spec.find(':');
            auto parseDec = [](const std::string& s, uint64_t limit) -> std::optional<uint64_t> {
                if (s.empty() || s.size() > 20) return std::nullopt;
                uint64_t v = 0;
                for (char c : s) {
                    if (c < '0' || c > '9') return std::nullopt;
                    if (v > (limit - (uint64_t)(c - '0')) / 10) return std::nullopt;
                    v = v * 10 + (uint64_t)(c - '0');
                }
                return v;
            };
            std::optional<uint64_t> idx, pages;
            if (colon != std::string::npos) {
                idx = parseDec(spec.substr(0, colon), 14);
                // A 64-bit memory's limits are at most 2^48 pages.
                pages = parseDec(spec.substr(colon + 1), (uint64_t)1 << 48);
            }
            if (!idx || !pages) {
                std::cerr << "error: " << arg << ": expected --max-memory=<memidx>:<pages>"
                             " with <memidx> in 0..14 and <pages> at most 2^48\n";
                return 2;
            }
            if (!args.maxMemoryPages.emplace((uint32_t)*idx, *pages).second) {
                std::cerr << "error: " << arg << ": memory " << *idx
                          << " was already given a maximum\n";
                return 2;
            }
            continue;
        }
        // -D<spec> / -D <spec> / -U<name> / -U <name>: kept in order, since
        // `-DX -UX` and `-UX -DX` mean different things.
        if (arg == "-D" || arg == "-U") {
            if (i + 1 >= argc) {
                std::cerr << "error: " << arg << " requires a macro name\n";
                return 2;
            }
            args.macroDefs.push_back({arg == "-D", argv[++i]});
            continue;
        }
        if (arg.rfind("-D", 0) == 0 || arg.rfind("-U", 0) == 0) {
            args.macroDefs.push_back({arg[1] == 'D', arg.substr(2)});
            continue;
        }
        if (arg == "-o") {
            if (!parseOutputPath(i, argc, argv, args.outPath)) {
                continue;
            }
            continue;
        }
        if (arg == "-I" || arg.rfind("-I", 0) == 0) {
            if (!parseIncludePath(i, argc, argv, args.includePaths)) {
                return 2;
            }
            continue;
        }
        // -isystem <dir>
        if (arg == "-isystem") {
            if (i + 1 < argc) {
                args.systemIncludePaths.push_back(argv[++i]);
            } else {
                std::cerr << "error: -isystem requires a path\n";
                return 2;
            }
            continue;
        }
        // -L <dir> or -L<dir>
        if (arg == "-L") {
            if (i + 1 < argc) {
                args.libraryPaths.push_back(argv[++i]);
            } else {
                std::cerr << "error: -L requires a path\n";
                return 2;
            }
            continue;
        }
        if (arg.rfind("-L", 0) == 0 && arg.size() > 2) {
            args.libraryPaths.push_back(arg.substr(2));
            continue;
        }
        // -l<name> (attached form only; -l with separate name is rare)
        if (arg.rfind("-l", 0) == 0 && arg.size() > 2) {
            args.linkLibraries.push_back(arg.substr(2));
            continue;
        }
        // --sysroot=<dir> or --sysroot <dir>
        if (arg == "--sysroot") {
            if (i + 1 < argc) {
                args.sysrootFlag = std::string(argv[++i]);
            } else {
                std::cerr << "error: --sysroot requires a path\n";
                return 2;
            }
            continue;
        }
        if (arg.rfind("--sysroot=", 0) == 0) {
            args.sysrootFlag = arg.substr(std::string("--sysroot=").size());
            continue;
        }
        // Anything else starting with `-` is an option this driver does not
        // know. It used to be dropped on the floor, so `-DFOO=1` compiled
        // clean with FOO undefined (#129); now it is an error, like any
        // other compiler.
        if (!arg.empty() && arg[0] == '-') {
            std::cerr << "error: unknown option '" << arg << "'\n";
            return 2;
        }
        if (!arg.empty()) args.inputPaths.push_back(arg);
    }
    return -1;
}

// Everything a Preprocessor takes from the command line: search paths, the
// sysroot, hosted vs freestanding (-ffreestanding, #172), and the -D/-U list.
// One place, because three sites open a preprocessor and the -D list has to
// reach all of them.
void configurePreprocessor(wvmcc::Preprocessor& pp, const CommandLineArgs& args,
                           const std::optional<std::string>& sysroot) {
    for (const auto& p : args.includePaths) pp.addIncludePath(p);
    for (const auto& p : args.systemIncludePaths) pp.addSystemIncludePath(p);
    if (sysroot) pp.setSysroot(*sysroot);
    pp.setHosted(!args.freestanding);
    for (const auto& [isDefine, text] : args.macroDefs) {
        if (isDefine) pp.addCommandLineDefine(text);
        else          pp.addCommandLineUndef(text);
    }
}

// Classify a command-line input by extension. `.c` (and `.i`, a preprocessed
// source) is compiled; `.o`/`.wasm`/`.obj` is a linkable object loaded into the
// link directly. Unknown extensions default to "compile as C source", matching
// the historical single-input behaviour.
enum class InputKind { Source, Object };
InputKind classifyInput(const std::string& path) {
    auto dot = path.find_last_of('.');
    auto slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return InputKind::Source; // no extension -> treat as source
    }
    std::string ext = path.substr(dot);
    if (ext == ".o" || ext == ".wasm" || ext == ".obj") return InputKind::Object;
    return InputKind::Source;
}

// Load a source file split into lines for caret rendering (#28, approach A).
// Line endings are stripped; an empty result means the file could not be read.
// Only the primary TU is loaded — positions from #included files (fileId is not
// yet tracked) simply fall back to the no-snippet form.
static std::vector<std::string> loadSourceLines(const std::string& path) {
    std::vector<std::string> lines;
    std::ifstream ifs(path);
    if (!ifs) return lines;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
    }
    return lines;
}

// Print the offending source line and a `^` caret under column `col` (1-based).
// Leading characters before the caret are reproduced from the source (tabs stay
// tabs) so the caret lines up regardless of the terminal's tab width.
static void printCaret(const std::string& srcLine, int col) {
    std::cerr << "    " << srcLine << "\n";
    std::string pad = "    ";
    for (int i = 0; i + 1 < col; ++i) {
        pad += (i < (int)srcLine.size() && srcLine[i] == '\t') ? '\t' : ' ';
    }
    std::cerr << pad << "^\n";
}

// Print a batch of diagnostics (#28). With a span, emit the
// `file:line:col: severity: message` header plus a source line + caret; without
// one, fall back to the legacy `severity: message`. A non-empty `hint` is shown
// as a trailing `note:` line.
//
// Approach B: the source file is resolved by the span's `fileId` through the
// preprocessor's SourceManager, so a caret renders for errors anywhere in the
// #include tree — not just the primary TU. Spans with no fileId (0, e.g. a
// synthetic span) fall back to `sourcePath`, read lazily from disk once.
void printDiagnostics(const std::vector<wvmcc::Diagnostic>& diagnostics,
                      const std::string& sourcePath = "",
                      const wvmcc::SourceManager* sm = nullptr) {
    std::vector<std::string> primaryLines;
    bool primaryLoaded = false;
    auto primary = [&]() -> const std::vector<std::string>& {
        if (!primaryLoaded) {
            if (!sourcePath.empty()) primaryLines = loadSourceLines(sourcePath);
            primaryLoaded = true;
        }
        return primaryLines;
    };

    for (const auto& d : diagnostics) {
        const char* sev = (d.severity == wvmcc::Diagnostic::Severity::Error) ? "error" :
                          (d.severity == wvmcc::Diagnostic::Severity::Warning) ? "warning" : "info";
        if (d.span) {
            const auto& b = d.span->begin;
            const std::string* path = sm ? sm->pathForId(b.fileId) : nullptr;
            const std::vector<std::string>* lines = sm ? sm->linesForId(b.fileId) : nullptr;
            std::string shownPath = path ? *path
                                  : (sourcePath.empty() ? std::string("<source>") : sourcePath);
            std::cerr << shownPath << ":" << b.line << ":" << b.column << ": "
                      << sev << ": " << d.message << "\n";
            const std::vector<std::string>& srcLines = lines ? *lines : primary();
            if (b.line >= 1 && b.line <= (int)srcLines.size()) {
                printCaret(srcLines[b.line - 1], b.column);
            }
        } else {
            std::cerr << sev << ": " << d.message << "\n";
        }
        if (!d.hint.empty()) {
            std::cerr << "note: " << d.hint << "\n";
        }
    }
}

// Exit-status policy, shared across phases (#80): any Error-severity diagnostic
// forces a non-zero exit. Mirrors the end-of-run scans semantic/codegen/linker
// already do, so preprocessor and parser errors stop the compile too. Warnings
// and infos do not count.
bool hasError(const std::vector<wvmcc::Diagnostic>& diagnostics) {
    for (const auto& d : diagnostics) {
        if (d.severity == wvmcc::Diagnostic::Severity::Error) return true;
    }
    return false;
}

// #255: the parser's enumeration constants, with the values the semantic
// pass recomputed for file-scope ones (see Semantic::fileScopeEnumValues).
static std::unordered_map<std::string, long long> enumConstantsFor(
        const wvmcc::parser::Parser& parser, const wvmcc::parser::Semantic& sem) {
    auto values = parser.getEnumConstants();
    for (const auto& [name, value] : sem.fileScopeEnumValues()) {
        auto it = values.find(name);
        if (it != values.end()) it->second = value;
    }
    return values;
}

// Run semantic analysis and report whether codegen may proceed. Sema appends
// into the parser's diagnostic list, whose earlier entries the caller already
// printed — so print only the entries sema adds. #27: any sema Error gates
// codegen even when sem.run() itself reports success; lowering a known-broken
// TU only yields cascading secondary diagnostics.
// #310: the AST passes run after Semantic has accepted the translation unit
// and before codegen, unless -O0 was given. They are the same at -Os and -O2
// (optimizations#10).
static void runAstPasses(wvmcc::parser::TranslationUnit& tu, const CommandLineArgs& args) {
    if (!args.optimize()) return;
    wvmcc::opt::PassManager pm;
    wvmcc::opt::addDefaultPasses(pm);
    pm.run(tu);
}

static bool runSemantic(wvmcc::parser::Semantic& sem,
                        wvmcc::parser::Parser& parser,
                        const std::string& path,
                        const wvmcc::SourceManager& sm) {
    size_t before = parser.getDiagnostics().size();
    bool ok = sem.run(parser.getDiagnosticsRef());
    std::vector<wvmcc::Diagnostic> added(
        parser.getDiagnostics().begin() + before, parser.getDiagnostics().end());
    printDiagnostics(added, path, &sm);
    return ok && !hasError(added);
}

// #27 / lowering-plan Step 5.3: render a module_validate() failure as a
// located diagnostic. The validator reports function-body errors as
// "func[N]:<detail>" where N indexes the module's *defined* functions; map N
// back to the C function that produced it — via codegen's per-function records
// for a fresh TU, or the export table for a linked module (whose functions no
// single TU's codegen describes).
static void printValidationError(const std::string& what,
                                 const WasmVM::WasmModule& module,
                                 const wvmcc::codegen::ModuleCodegen* codegen,
                                 const std::string& sourcePath,
                                 const wvmcc::SourceManager* sm) {
    size_t funcIdx = SIZE_MAX;
    std::string detail = what;
    if (what.rfind("func[", 0) == 0) {
        size_t close = what.find("]:");
        if (close != std::string::npos) {
            funcIdx = std::strtoull(what.c_str() + 5, nullptr, 10);
            detail = what.substr(close + 2);
        }
    }

    std::string name;
    std::optional<wvmcc::SourceSpan> span;
    if (funcIdx != SIZE_MAX) {
        if (codegen) {
            const auto& info = codegen->getCodeFuncInfo();
            auto it = info.find(funcIdx);
            if (it != info.end()) {
                name = it->second.name;
                span = it->second.span;
            }
        }
        if (name.empty()) {
            // Exports index the full function space (imports first), while the
            // validator's N counts defined functions only.
            size_t numFuncImports = 0;
            for (const auto& imp : module.imports) {
                if (std::holds_alternative<WasmVM::index_t>(imp.desc)) {
                    ++numFuncImports;
                }
            }
            for (const auto& exp : module.exports) {
                if (exp.desc == WasmVM::WasmExport::DescType::func
                    && exp.index == numFuncImports + funcIdx) {
                    name = exp.name;
                    break;
                }
            }
        }
    }

    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = name.empty()
        ? "module validation failed: " + detail
        : "module validation failed in function '" + name + "': " + detail;
    d.span = span;
    printDiagnostics({d}, sourcePath, sm);
}

void printTokenStats(const std::vector<wvmcc::parser::Token>& tokens) {
    size_t kw = 0, id = 0, intc = 0, floatc = 0, enumc = 0, chart = 0, str = 0, punct = 0;
    for (const auto& t : tokens) {
        std::visit([&](auto&& tok){
            using T = std::decay_t<decltype(tok)>;
            if constexpr (std::is_same_v<T, wvmcc::parser::KeywordToken>) ++kw;
            else if constexpr (std::is_same_v<T, wvmcc::parser::IdentifierToken>) ++id;
            else if constexpr (std::is_same_v<T, wvmcc::parser::IntegerToken>) ++intc;
            else if constexpr (std::is_same_v<T, wvmcc::parser::FloatingToken>) ++floatc;
            else if constexpr (std::is_same_v<T, wvmcc::parser::EnumerationToken>) ++enumc;
            else if constexpr (std::is_same_v<T, wvmcc::parser::CharacterToken>) ++chart;
            else if constexpr (std::is_same_v<T, wvmcc::parser::StringLiteralToken>) ++str;
            else if constexpr (std::is_same_v<T, wvmcc::parser::PunctuatorToken>) ++punct;
        }, t.v);
    }
    std::cout << "tokens=" << tokens.size()
              << " keywords=" << kw << " identifiers=" << id
              << " int_consts=" << intc << " float_consts=" << floatc << " enum_consts=" << enumc << " char_consts=" << chart
              << " strings=" << str << " punctuators=" << punct << std::endl;
}

// Outcome of compiling one `.c` translation unit. `ok==false` means a
// diagnostic was already printed and the caller should exit non-zero. The
// reloc vectors are copied out of the (transient) ModuleCodegen so they can be
// handed to the linker after codegen is destroyed.
struct CompileResult {
    bool ok = false;
    WasmVM::WasmModule module;
    std::vector<wvmcc::link::DataPtrSite> dataRelocs;
    std::vector<wvmcc::link::DataPtrSite> funcPtrRelocs;
    // LANG-6.6-06: address-constant pointers baked into data segments.
    std::vector<wvmcc::link::DataSegPtrSite> dataSegDataRelocs;
    std::vector<wvmcc::link::DataSegPtrSite> dataSegFuncPtrRelocs;
    // #152: exports that exist only for symbol resolution.
    std::vector<std::string> linkOnlyExports;
    // #169: largest static-data alignment, as `wvmcc.data-align` would carry it.
    uint64_t dataAlign = 8;
    // #220: addresses of objects other TUs define, as reloc.DATASYM carries them.
    std::vector<wvmcc::link::DataSegSymSite> dataSegSymRelocs;
    // wvmcc#344: the TU's shadow-stack frames, as wvmcc.frames carries them.
    std::vector<wvmcc::link::FrameRecord> frames;
    // The TU's described functions, as wvmcc.signatures carries them.
    std::vector<wvmcc::link::SignatureRecord> signatures;
};

// Compile a single source TU (preprocess → parse → semantic → codegen) into a
// WasmModule, in the given compile mode. Diagnostics are printed here; on the
// first error `ok` stays false. Each call gets a fresh Preprocessor so multiple
// TUs in one invocation do not share macro/include state.
static CompileResult compileSource(const std::string& path,
                                   const CommandLineArgs& args,
                                   const std::optional<std::string>& sysroot,
                                   bool freestanding) {
    CompileResult result;

    wvmcc::Preprocessor pp;
    configurePreprocessor(pp, args, sysroot);

    if (!pp.open(path)) {
        std::cerr << "preprocess error: failed to open input: " << path << std::endl;
        return result;
    }

    wvmcc::parser::Lexer lex(pp);
    wvmcc::parser::Parser parser(lex);
    wvmcc::parser::TranslationUnitPtr tu = parser.parseTranslationUnit();
    printDiagnostics(pp.getDiagnostics(), path, &pp.sourceManager());
    printDiagnostics(parser.getDiagnostics(), path, &pp.sourceManager());
    if (hasError(pp.getDiagnostics()) || hasError(parser.getDiagnostics())) {
        return result;
    }

    wvmcc::parser::Semantic sem(tu, false);
    sem.setFreestanding(freestanding);   // #317
    if (!runSemantic(sem, parser, path, pp.sourceManager())) {
        return result;
    }
    runAstPasses(*tu, args);

    wvmcc::codegen::ModuleCodegen codegen(sem);
    codegen.setEnumConstants(enumConstantsFor(parser, sem));
    codegen.setCheckMemoryClaims(args.checkMemoryClaims);   // #333
    if (freestanding) {
        codegen.setCompileMode(wvmcc::codegen::CompileMode::Freestanding);
    }
    result.module = codegen.generate(tu);

    const auto& codegenDiags = codegen.getDiagnostics();
    if (!codegenDiags.empty()) {
        printDiagnostics(codegenDiags, path, &pp.sourceManager());
        for (const auto& d : codegenDiags) {
            if (d.severity == wvmcc::Diagnostic::Severity::Error) return result;
        }
    }

    if (auto err = WasmVM::module_validate(result.module)) {
        printValidationError(err->what(), result.module, &codegen, path,
                             &pp.sourceManager());
        return result;
    }

    // optimizations#13: a TU linked straight from source is optimized on its
    // own first, as `-c` would, while its shadow-stack frames are still known
    // (the linked module carries none); its relocations follow.
    if (!freestanding && args.optimize()) {
        if (auto error = wvmcc::codegen::optimizeObject(result.module, codegen, args.optLevel)) {
            std::cerr << "error: internal error: " << *error << "\n";
            return result;
        }
    }

    // M2-L8 / #79: copy the data-pointer and function-pointer reloc sites out
    // of codegen so the linker can rebase them after this codegen is gone.
    for (const auto& rel : codegen.getRelocations()) {
        result.dataRelocs.push_back(
            {(uint32_t)rel.codeFuncIdx, (uint32_t)rel.instrIdx});
    }
    for (const auto& rel : codegen.getFuncPtrRelocs()) {
        result.funcPtrRelocs.push_back(
            {(uint32_t)rel.codeFuncIdx, (uint32_t)rel.instrIdx});
    }
    // LANG-6.6-06: address-constant pointers baked into data segments.
    for (const auto& rel : codegen.getDataSegDataRelocs()) {
        result.dataSegDataRelocs.push_back(
            {(uint32_t)rel.dataIndex, (uint32_t)rel.byteOffset});
    }
    for (const auto& rel : codegen.getDataSegFuncPtrRelocs()) {
        result.dataSegFuncPtrRelocs.push_back(
            {(uint32_t)rel.dataIndex, (uint32_t)rel.byteOffset});
    }
    for (const auto& rel : codegen.getDataSegSymRelocs()) {
        result.dataSegSymRelocs.push_back(
            {(uint32_t)rel.dataIndex, (uint32_t)rel.byteOffset, rel.name});
    }
    // wvmcc#344: the frames, as optimizeObject left them.
    for (const auto& [func, funcFrames] : codegen.getFrames()) {
        for (const auto& frame : funcFrames) {
            result.frames.push_back({(uint32_t)func, frame.framePointerLocal, frame.frameSize,
                                     frame.objects});
        }
    }
    result.linkOnlyExports = codegen.getLinkOnlyExports();
    result.signatures = codegen.getSignatures();
    if (codegen.getDataMaxAlign() > 8) result.dataAlign = codegen.getDataMaxAlign();
    result.ok = true;
    return result;
}

int main(int argc, char** argv) {
    CommandLineArgs args;
    int parseResult = parseCommandLine(argc, argv, args);
    if (parseResult >= 0) return parseResult;

    if (args.inputPaths.empty()) {
        std::cerr << "error: no input file specified\n";
        showHelp();
        return 2;
    }

    // Resolve sysroot (4-tier: --sysroot > WVMCC_SYSROOT > argv[0]-relative
    // > unset). The result feeds preprocessor include search (M2-I) and the
    // link phase.
    wvmcc::SysrootEnv srEnv;
    srEnv.cliFlag = args.sysrootFlag;
    srEnv.envVar  = std::getenv("WVMCC_SYSROOT");
    srEnv.argv0   = argc > 0 ? argv[0] : nullptr;
    auto sysroot = wvmcc::resolveSysroot(srEnv);

    // ---------------------------------------------------------------------
    // Single-source early-exit modes (-E, --ast). These act on exactly one
    // source TU and write to stdout / an AST file; they are not link inputs.
    // ---------------------------------------------------------------------
    if (args.preprocessOnly || args.dumpAst) {
        if (args.inputPaths.size() != 1) {
            std::cerr << "error: " << (args.preprocessOnly ? "-E" : "--ast")
                      << " accepts a single input file\n";
            return 2;
        }
        const std::string& input = args.inputPaths.front();

        wvmcc::Preprocessor pp;
        configurePreprocessor(pp, args, sysroot);
        if (!pp.open(input)) {
            std::cerr << "preprocess error: failed to open input" << std::endl;
            return 1;
        }

        if (args.preprocessOnly) {
            while (auto tok = pp.next()) std::cout << tok->lexeme;
            printDiagnostics(pp.getDiagnostics(), input, &pp.sourceManager());
            return hasError(pp.getDiagnostics()) ? 1 : 0;
        }

        // --ast
        wvmcc::parser::Lexer lex(pp);
        wvmcc::parser::Parser parser(lex);
        wvmcc::parser::TranslationUnitPtr tu = parser.parseTranslationUnit();
        printDiagnostics(pp.getDiagnostics(), input, &pp.sourceManager());
        printDiagnostics(parser.getDiagnostics(), input, &pp.sourceManager());
        if (hasError(pp.getDiagnostics()) || hasError(parser.getDiagnostics())) {
            return 1;
        }
        size_t slash = input.find_last_of("/\\");
        size_t dot = input.find_last_of('.');
        std::string base =
            (dot != std::string::npos && (slash == std::string::npos || dot > slash))
                ? input.substr(0, dot) : input;
        std::string astPath = base + "_ast.xml";
        std::ofstream ofs(astPath);
        if (!ofs) {
            std::cerr << "error: cannot open AST output file: " << astPath << std::endl;
            return 1;
        }
        wvmcc::parser::ASTPrinter printer(ofs);
        printer.print(tu);
        ofs.flush();
        return 0;
    }

    // #150: -c asks for a linkable object, -ffreestanding for a self-contained
    // module with no link step. The branch below serves both and keys every
    // decision on -ffreestanding, so given both it would drop -c silently.
    if (args.compileOnly && args.freestanding) {
        std::cerr << "error: -c cannot be used with -ffreestanding "
                     "(-ffreestanding emits a self-contained module and has no "
                     "link step)\n";
        return 2;
    }
    // #162: an object's memories are imports; their limits are set when the
    // link defines them, so a maximum given to -c would be silently dropped.
    if (args.compileOnly && !args.maxMemoryPages.empty()) {
        std::cerr << "error: --max-memory cannot be used with -c (memory limits "
                     "are set when the program is linked; pass it to the link)\n";
        return 2;
    }

    // ---------------------------------------------------------------------
    // -ffreestanding / -c: emit one object per source straight to disk. These
    // are per-TU and never run the linker. With `-o`, only a single input is
    // allowed (the output name is unambiguous then). The codegen object is kept
    // alive here so write_module_to_file can append its reloc/linking sections.
    // ---------------------------------------------------------------------
    if (args.freestanding || args.compileOnly) {
        const char* mode = args.freestanding ? "-ffreestanding" : "-c";
        for (const auto& input : args.inputPaths) {
            if (classifyInput(input) == InputKind::Object) {
                std::cerr << "error: object input '" << input
                          << "' cannot be used with " << mode << "\n";
                return 2;
            }
        }
        if (args.inputPaths.size() != 1 && !args.outPath.empty()) {
            std::cerr << "error: cannot specify -o with multiple inputs in "
                      << mode << " mode\n";
            return 2;
        }
        for (const auto& input : args.inputPaths) {
            wvmcc::Preprocessor pp;
            configurePreprocessor(pp, args, sysroot);
            if (!pp.open(input)) {
                std::cerr << "preprocess error: failed to open input: " << input
                          << std::endl;
                return 1;
            }
            wvmcc::parser::Lexer lex(pp);
            wvmcc::parser::Parser parser(lex);
            wvmcc::parser::TranslationUnitPtr tu = parser.parseTranslationUnit();
            printDiagnostics(pp.getDiagnostics(), input, &pp.sourceManager());
            printDiagnostics(parser.getDiagnostics(), input, &pp.sourceManager());
            if (hasError(pp.getDiagnostics()) || hasError(parser.getDiagnostics())) {
                return 1;
            }
            wvmcc::parser::Semantic sem(tu, false);
            sem.setFreestanding(args.freestanding);   // #317
            if (!runSemantic(sem, parser, input, pp.sourceManager())) {
                return 1;
            }
            runAstPasses(*tu, args);
            wvmcc::codegen::ModuleCodegen codegen(sem);
            codegen.setEnumConstants(enumConstantsFor(parser, sem));
            codegen.setCheckMemoryClaims(args.checkMemoryClaims);   // #333
            if (args.freestanding) {
                codegen.setCompileMode(wvmcc::codegen::CompileMode::Freestanding);
                codegen.setMemoryMaxPages(args.maxMemoryPages);
            }
            auto module = codegen.generate(tu);
            const auto& codegenDiags = codegen.getDiagnostics();
            if (!codegenDiags.empty()) {
                printDiagnostics(codegenDiags, input, &pp.sourceManager());
                for (const auto& d : codegenDiags) {
                    if (d.severity == wvmcc::Diagnostic::Severity::Error) return 1;
                }
            }
            if (auto err = WasmVM::module_validate(module)) {
                printValidationError(err->what(), module, &codegen, input,
                                     &pp.sourceManager());
                return 1;
            }
            // optimizations#5: a -ffreestanding module is final (it carries no
            // reloc sections), so the wasm optimizer runs on it as the linker
            // does on a linked one. Its exports are its interface, so they
            // stay roots. Without main it has neither exports nor a start
            // function, so dead-functions would remove every function: it is
            // left out then. optimizations#6: a -c object is optimized too,
            // with its relocations kept up to date (ObjectOptimizer.hpp).
            if (args.compileOnly && args.optimize()) {
                if (auto error = wvmcc::codegen::optimizeObject(module, codegen, args.optLevel)) {
                    std::cerr << "error: internal error: " << *error << "\n";
                    return 1;
                }
            }
            if (args.freestanding && args.optimize()) {
                WasmVM::Opt::Options options;
                options.level = args.optLevel;
                options.exports_are_roots = true;
                options.remove_dead_functions = module.start.has_value();
                // optimizations#13: mem[1] is the shadow stack.
                if (auto error = wvmcc::codegen::declareShadowStack(module, codegen, options)) {
                    std::cerr << "error: internal error: " << *error << "\n";
                    return 1;
                }
                const WasmVM::Opt::Result result =
                    WasmVM::Opt::optimize(module, options);
                if (!result.ok) {
                    std::cerr << "error: internal error: ";
                    if (result.failed_pass.empty()) {
                        std::cerr << "the module does not validate before optimization: ";
                    } else {
                        std::cerr << "optimizer pass '" << result.failed_pass
                                  << "' produced an invalid module and was rolled back: ";
                    }
                    std::cerr << result.message << "\n";
                    return 1;
                }
            }
            std::string outFile = args.outPath;
            if (outFile.empty()) {
                size_t slash = input.find_last_of("/\\");
                size_t dot = input.find_last_of('.');
                std::string base =
                    (dot != std::string::npos &&
                     (slash == std::string::npos || dot > slash))
                        ? input.substr(0, dot) : input;
                outFile = base + (args.freestanding ? ".wasm" : ".o");
            }
            finishNames(module, outFile, /*isObject=*/!args.freestanding, args.stripNames);
            if (!write_module_to_file(module, outFile, &codegen)) return 1;
            if (args.verbose) printCodeStats(module, outFile, &codegen);
        }
        return 0;
    }

    // ---------------------------------------------------------------------
    // Link path: compile every `.c` source, load every `.o`/`.wasm` object,
    // then run the integrated linker over all of them plus the archives.
    // ---------------------------------------------------------------------
    const std::string target = args.outPath.empty() ? std::string("a.wasm") : args.outPath;

    wvmcc::link::LinkOptions linkOpts;
    linkOpts.verbose = args.verbose;
    linkOpts.no_stdlib = args.noStdLib;
    linkOpts.opt_level = args.optLevel;  // optimizations#5, #10: -O0 turns it off
    linkOpts.map_path = args.mapPath;
    linkOpts.import_modules = args.importModules;
    linkOpts.max_memory_pages = args.maxMemoryPages;
    if (sysroot) linkOpts.sysroot = *sysroot;

    std::vector<wvmcc::link::LinkInput> linkInputs;
    for (const auto& input : args.inputPaths) {
        if (classifyInput(input) == InputKind::Object) {
            // Object input: decode + parse its reloc sections, link directly.
            std::string err;
            auto obj = wvmcc::link::loadObjectFile(input, err);
            if (!obj) {
                std::cerr << "error: " << err << "\n";
                return 1;
            }
            wvmcc::link::LinkInput in;
            in.source = std::move(*obj);
            linkInputs.push_back(std::move(in));
            continue;
        }
        // Source input: compile to an in-memory linkable module.
        CompileResult cr = compileSource(input, args, sysroot, /*freestanding=*/false);
        if (!cr.ok) return 1;
        wvmcc::link::LinkInput::InMemoryModule mod{
            std::move(cr.module), input, std::move(cr.dataRelocs),
            std::move(cr.funcPtrRelocs), std::move(cr.dataSegDataRelocs),
            std::move(cr.dataSegFuncPtrRelocs), std::move(cr.linkOnlyExports),
            cr.dataAlign, std::move(cr.dataSegSymRelocs), std::move(cr.frames),
            std::move(cr.signatures)};
        wvmcc::link::LinkInput in;
        in.source = std::move(mod);
        linkInputs.push_back(std::move(in));
    }

    // Resolve a `-l<name>` to `lib<name>.a` under a `-L` dir or <sysroot>/lib.
    auto resolveLib = [&](const std::string& name) -> std::optional<std::string> {
        const std::string file = "lib" + name + ".a";
        for (const auto& dir : args.libraryPaths) {
            std::filesystem::path p = std::filesystem::path(dir) / file;
            if (std::filesystem::exists(p)) return p.string();
        }
        if (sysroot) {
            std::filesystem::path p =
                std::filesystem::path(*sysroot) / "lib" / file;
            if (std::filesystem::exists(p)) return p.string();
        }
        return std::nullopt;
    };

    // M2-L4: archive inputs. The linker pulls members lazily to satisfy
    // unresolved imports. Explicit `-l<name>` archives come first; libc is
    // appended last (default link) unless -nostdlib was given, mirroring cc.
    std::vector<std::string> libs = args.linkLibraries;
    if (!args.noStdLib) libs.push_back("c");
    for (const auto& lib : libs) {
        auto path = resolveLib(lib);
        if (!path) {
            // Missing libc with no sysroot is non-fatal (freestanding-style
            // builds link nothing); a missing explicit -l is an error.
            if (lib == "c" && !args.noStdLib &&
                std::find(args.linkLibraries.begin(), args.linkLibraries.end(),
                          "c") == args.linkLibraries.end()) {
                continue;
            }
            std::cerr << "error: cannot find -l" << lib
                      << " (lib" << lib << ".a) in -L paths or sysroot/lib\n";
            return 1;
        }
        wvmcc::link::LinkInput::ArchivePath ap{*path};
        wvmcc::link::LinkInput in;
        in.source = std::move(ap);
        linkInputs.push_back(std::move(in));
    }

    auto linkResult = wvmcc::link::link(std::move(linkInputs), linkOpts);

    if (args.verbose) {
        for (const auto& line : linkResult.log) {
            std::cerr << line << "\n";
        }
    }

    if (!linkResult.ok) {
        // Errors were appended to the log; surface them on stderr even
        // when not verbose.
        if (!args.verbose) {
            for (const auto& line : linkResult.log) {
                if (line.rfind("error:", 0) == 0) std::cerr << line << "\n";
            }
        }
        return 1;
    }

    if (auto err = WasmVM::module_validate(linkResult.module)) {
        printValidationError(err->what(), linkResult.module, nullptr, "",
                             nullptr);
        return 1;
    }

    // The linker output is the final binary — no reloc.CODE / linking
    // sections (M2-L8 strips them after applying), so pass nullptr for cg.
    finishNames(linkResult.module, target, /*isObject=*/false, args.stripNames);
    if (!write_module_to_file(linkResult.module, target, nullptr, &linkResult.signatures)) return 1;
    if (args.verbose) printCodeStats(linkResult.module, target, nullptr);
    return 0;
}
