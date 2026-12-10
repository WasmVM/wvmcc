// #339: wvmcc writes the wasm name section by default; -s / --strip-names
// leave it out.
//
// A name is checked against the module's structure, not only for being there:
// each test function has a different number of parameters, so a name that
// landed on the wrong function index shows up as a parameter-count mismatch,
// and its parameter names must be the C ones. That is checked on a -c object,
// on a module linked from two objects at -O0, and on the same link with the
// optimizer at its default level (which inlines and removes functions, and so
// renumbers what is left). The optimized link has a third TU whose only
// function is never called and calls an extern nobody defines: the optimizer
// removes the function, then the linker prunes the import it leaves unused,
// which moves every defined function down one index.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>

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

static void write(const std::string& path, const std::string& text) {
    std::ofstream(path) << text;
}

static std::optional<WasmVM::WasmModule> decode(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    std::stringstream buf;
    buf << f.rdbuf();
    std::istringstream in(buf.str(), std::ios::binary);
    try {
        return WasmVM::module_decode(in);
    } catch (...) {
        return std::nullopt;
    }
}

static WasmVM::index_t funcImports(const WasmVM::WasmModule& m) {
    WasmVM::index_t n = 0;
    for (const auto& imp : m.imports)
        if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++n;
    return n;
}

// The function index the name section gives `name`, if any.
static std::optional<WasmVM::index_t> funcNamed(const WasmVM::WasmModule& m,
                                                const std::string& name) {
    for (const auto& [idx, n] : m.names.funcs)
        if (n == name) return idx;
    return std::nullopt;
}

// Whether the function named `name` is a defined function with `params`
// parameters whose local names start with `paramNames` (in order).
static bool namedFunctionMatches(const WasmVM::WasmModule& m, const std::string& name,
                                 const std::vector<std::string>& paramNames) {
    auto idx = funcNamed(m, name);
    if (!idx) {
        std::fprintf(stderr, "  no function named %s\n", name.c_str());
        return false;
    }
    const WasmVM::index_t imports = funcImports(m);
    if (*idx < imports || *idx - imports >= m.funcs.size()) {
        std::fprintf(stderr, "  %s names index %u, not a defined function\n", name.c_str(), *idx);
        return false;
    }
    const auto& func = m.funcs[*idx - imports];
    const size_t params = m.types.at(func.typeidx).func().params.size();
    if (params != paramNames.size()) {
        std::fprintf(stderr, "  %s (index %u) has %zu params, expected %zu\n", name.c_str(),
                     *idx, params, paramNames.size());
        return false;
    }
    auto locals = m.names.locals.find(*idx);
    for (size_t k = 0; k < paramNames.size(); ++k) {
        if (locals == m.names.locals.end() || !locals->second.count((WasmVM::index_t)k) ||
            locals->second.at((WasmVM::index_t)k) != paramNames[k]) {
            std::fprintf(stderr, "  %s: param %zu is not named %s\n", name.c_str(), k,
                         paramNames[k].c_str());
            return false;
        }
    }
    return true;
}

// Every function with local names also has a function name, and each local
// name indexes a local the function has (parameters included).
static bool localsConsistent(const WasmVM::WasmModule& m) {
    const WasmVM::index_t imports = funcImports(m);
    for (const auto& [idx, locals] : m.names.locals) {
        if (!m.names.funcs.count(idx) || idx < imports || idx - imports >= m.funcs.size()) {
            std::fprintf(stderr, "  local names at index %u, which has no function name\n", idx);
            return false;
        }
        const auto& f = m.funcs[idx - imports];
        const size_t count = m.types.at(f.typeidx).func().params.size() + f.locals.size();
        if (!locals.empty() && locals.rbegin()->first >= count) {
            std::fprintf(stderr, "  %s: local name past its %zu locals\n",
                         m.names.funcs.at(idx).c_str(), count);
            return false;
        }
    }
    return true;
}

// Whether the function named `fn` has a local named `local`.
static bool hasLocal(const WasmVM::WasmModule& m, const std::string& fn, const std::string& local) {
    auto idx = funcNamed(m, fn);
    if (!idx || !m.names.locals.count(*idx)) return false;
    for (const auto& [k, n] : m.names.locals.at(*idx))
        if (n == local) return true;
    return false;
}

static bool hasName(const std::map<WasmVM::index_t, std::string>& names, const std::string& n) {
    for (const auto& [idx, s] : names)
        if (s == n) return true;
    return false;
}

int main() {
    const std::string wvmcc = WVMCC_EXE;

    // Two TUs. Every function has its own parameter count; `helper` is a
    // static in both, under the same name.
    write("t339_a.c",
          "static int helper(int one) { return one + 1; }\n"
          "int table[3] = {1, 2, 3};\n"
          "int twice(int left, int right) {\n"
          "    int sum = left + right; int *p = &sum;\n"
          "    return *p + helper(left);\n"
          "}\n");
    write("t339_b.c",
          "static int helper(int x, int y, int z) { return x * y + z; }\n"
          "int twice(int left, int right);\n"
          "extern int table[3];\n"
          "int main(void) {\n"
          "    static int once = 5;\n"
          "    int acc = 0;\n"
          "    for (int i = 0; i < 3; ++i) acc += twice(table[i], once);\n"
          "    return helper(acc, 2, 1) & 0x7f;\n"
          "}\n");

    write("t339_c.c",
          "int never_defined(int);\n"
          "int unused_fn(int v) { return never_defined(v) + 1; }\n");

    // A -c object: C names for functions, parameters, wasm locals and data;
    // the frame pointer is `$fp`; imports keep their import names; no module
    // name.
    {
        EXPECT(run(wvmcc + " -O0 -c t339_a.c -o t339_a.o") == 0, "-c a.c");
        auto m = decode("t339_a.o");
        EXPECT(m.has_value(), "decode t339_a.o");
        if (m) {
            EXPECT(namedFunctionMatches(*m, "helper", {"one"}), "object: helper(one)");
            EXPECT(namedFunctionMatches(*m, "twice", {"left", "right"}), "object: twice(left, right)");
            auto idx = funcNamed(*m, "twice");
            bool fp = false, p = false;
            if (idx && m->names.locals.count(*idx))
                for (const auto& [k, n] : m->names.locals.at(*idx)) {
                    fp |= n == "$fp";
                    p |= n == "p";
                }
            EXPECT(fp && p, "object: twice's frame pointer is $fp and its local p is named");
            EXPECT(hasName(m->names.datas, "table"), "object: data segment `table`");
            EXPECT(hasName(m->names.mems, "__linear_memory") &&
                   hasName(m->names.mems, "__stack_memory"), "object: imported memories");
            EXPECT(hasName(m->names.globals, "__stack_pointer"), "object: imported __stack_pointer");
            EXPECT(!m->names.module.has_value(), "object: no module name");
        }
    }

    EXPECT(run(wvmcc + " -O0 -c t339_b.c -o t339_b.o") == 0, "-c b.c");

    // Linked from the two objects at -O0: every function keeps its name at its
    // final index, both statics `helper` included; the module is named after
    // the output file.
    {
        EXPECT(run(wvmcc + " -O0 t339_a.o t339_b.o -o t339_o0.wasm") == 0, "link -O0");
        auto m = decode("t339_o0.wasm");
        EXPECT(m.has_value(), "decode t339_o0.wasm");
        if (m) {
            EXPECT(namedFunctionMatches(*m, "twice", {"left", "right"}), "-O0: twice(left, right)");
            EXPECT(namedFunctionMatches(*m, "main", {}), "-O0: main()");
            EXPECT(hasLocal(*m, "main", "acc"), "-O0: main's local acc");
            EXPECT(localsConsistent(*m), "-O0: local names sit on named functions");
            int helpers = 0;
            bool one = false, three = false;
            const WasmVM::index_t imports = funcImports(*m);
            for (const auto& [idx, n] : m->names.funcs) {
                if (n != "helper" || idx < imports) continue;
                ++helpers;
                const size_t params =
                    m->types.at(m->funcs.at(idx - imports).typeidx).func().params.size();
                one |= params == 1;
                three |= params == 3;
            }
            EXPECT(helpers == 2 && one && three, "-O0: both statics named helper, at their own indices");
            EXPECT(m->names.module == std::optional<std::string>("t339_o0"), "-O0: module name");
            EXPECT(hasName(m->names.globals, "__stack_pointer") &&
                   hasName(m->names.globals, "__heap_base"), "-O0: crt0's globals");
            EXPECT(hasName(m->names.datas, "table") && hasName(m->names.datas, "once"),
                   "-O0: data segments of both TUs");
        }
    }

    // The same link with the optimizer on at its default level: what is left
    // still carries the right names.
    {
        EXPECT(run(wvmcc + " t339_a.c t339_b.c t339_c.c -o t339_opt.wasm") == 0, "link default level");
        auto m = decode("t339_opt.wasm");
        EXPECT(m.has_value(), "decode t339_opt.wasm");
        if (m) {
            EXPECT(namedFunctionMatches(*m, "main", {}), "optimized: main()");
            EXPECT(hasLocal(*m, "main", "acc"), "optimized: main keeps its local acc");
            EXPECT(localsConsistent(*m), "optimized: local names sit on named functions");
            const WasmVM::index_t imports = funcImports(*m);
            for (const auto& [idx, n] : m->names.funcs) {
                if (idx < imports) continue;
                EXPECT(idx - imports < m->funcs.size(), "optimized: every function name is in range");
                if (n == "twice") EXPECT(namedFunctionMatches(*m, "twice", {"left", "right"}),
                                         "optimized: twice(left, right) if kept");
            }
            EXPECT(!funcNamed(*m, "never_defined") && !funcNamed(*m, "unused_fn"),
                   "optimized: the pruned import and the removed function have no names");
            EXPECT(m->names.module == std::optional<std::string>("t339_opt"), "optimized: module name");
        }
    }

    // -s and --strip-names: no name section, on a link and on an object.
    {
        EXPECT(run(wvmcc + " -s t339_a.c t339_b.c -o t339_s.wasm") == 0, "link -s");
        auto s = decode("t339_s.wasm");
        EXPECT(s && s->names.empty(), "-s: linked module has no names");
        EXPECT(run(wvmcc + " --strip-names -c t339_a.c -o t339_s.o") == 0, "-c --strip-names");
        auto o = decode("t339_s.o");
        EXPECT(o && o->names.empty(), "--strip-names: object has no names");
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("name section: all checks passed\n");
    return 0;
}
