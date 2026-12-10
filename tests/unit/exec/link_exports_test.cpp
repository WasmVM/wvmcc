// #152: a multi-TU final module exports only its interface. In linkable mode
// every non-static function and object is exported so the linker can resolve
// names across TUs; those symbol-table exports must not survive into the final
// module. The same source then gets the same interface whether it is built as
// one freestanding TU or split and linked — through `.o` objects, in-memory
// TUs, or libc.a members.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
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

static std::set<std::string> exports_of(const std::string& path) {
    std::set<std::string> out;
    std::ifstream f(path, std::ios::binary);
    if (!f) return out;
    std::stringstream buf;
    buf << f.rdbuf();
    std::istringstream in(buf.str(), std::ios::binary);
    try {
        for (const auto& ex : WasmVM::module_decode(in).exports) out.insert(ex.name);
    } catch (...) {
        std::fprintf(stderr, "cannot decode %s\n", path.c_str());
    }
    return out;
}

static void write(const std::string& path, const std::string& text) {
    std::ofstream(path) << text;
}

int main() {
    const std::string wvmcc = WVMCC_EXE;

    write("t152_lib.c",
          "static int  s_fn(void){ return 1; }\n"
          "int         helper(void){ return s_fn() + 1; }\n"
          "__attribute__((visibility(\"hidden\"))) int helper_hidden(void){ return 3; }\n"
          "int         shared_state = 4;\n"
          "__attribute__((export_name(\"entry\"))) int entry(void)"
          "{ return helper() + helper_hidden() + shared_state; }\n");
    write("t152_other.c",
          "int helper(void); int helper_hidden(void); extern int shared_state;\n"
          "__attribute__((export_name(\"entry2\"))) int entry2(void)"
          "{ return helper() + helper_hidden() + shared_state; }\n");
    write("t152_main.c",
          "int helper(void); int entry(void); int entry2(void);\n"
          "int main(void){ return entry() + entry2() + helper(); }\n");

    const std::set<std::string> iface = {"entry", "entry2"};

    // Objects: each keeps its symbol-table exports — resolution needs them.
    {
        EXPECT(run(wvmcc + " -c t152_lib.c -o t152_lib.o") == 0, "-c lib.c");
        EXPECT(run(wvmcc + " -c t152_other.c -o t152_other.o") == 0, "-c other.c");
        auto ex = exports_of("t152_lib.o");
        EXPECT(ex.count("helper") && ex.count("helper_hidden") && ex.count("shared_state"),
               "object still exports its symbol table");
    }

    // Final module from objects: only the interface.
    {
        EXPECT(run(wvmcc + " -nostdlib t152_lib.o t152_other.o -o t152_objs.wasm") == 0,
               "link objects");
        EXPECT(exports_of("t152_objs.wasm") == iface,
               "objects: final exports are exactly entry, entry2");
    }

    // Final module from in-memory TUs: same.
    {
        EXPECT(run(wvmcc + " -nostdlib t152_lib.c t152_other.c -o t152_srcs.wasm") == 0,
               "link sources");
        EXPECT(exports_of("t152_srcs.wasm") == iface,
               "sources: final exports are exactly entry, entry2");
    }

    // Executable with libc: no libc.a member's symbol table leaks either, and
    // cross-TU resolution still works — entry 9 + entry2 9 + helper 2 = 20.
    {
        const std::string out = "t152_exe.wasm";
        EXPECT(run(wvmcc + " -isystem " RUNTIME_INCDIR " t152_main.c t152_lib.c t152_other.c"
                   " -L " RUNTIME_LIBDIR " -lc -o " + out) == 0,
               "link executable");
        std::set<std::string> want = iface;
        want.insert("main");
        EXPECT(exports_of(out) == want,
               "executable: final exports are exactly main, entry, entry2");
#ifdef WASMVM_EXE
        EXPECT(run(std::string("'") + WASMVM_EXE + "' " + out) == 20,
               "executable runs and returns 20");
#endif
    }

    for (const char* f : {"t152_lib.c", "t152_other.c", "t152_main.c", "t152_lib.o",
                          "t152_other.o", "t152_objs.wasm", "t152_srcs.wasm",
                          "t152_exe.wasm"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // The export sets were checked, but the executable run was not; report a
    // skip (CMake's SKIP_RETURN_CODE) rather than a pass.
    std::cout << "SKIP: executable run check (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all link-exports tests passed\n";
    return 0;
#endif
}
