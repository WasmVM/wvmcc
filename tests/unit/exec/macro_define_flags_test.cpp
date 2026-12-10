// #129: the driver rejects options it does not know, and -D / -U define and
// undefine macros before the first line of the primary file.
//
// Everything here drives the real wvmcc binary. Preprocessor-visible effects
// are read back through -E; that -D reaches the compile paths as well is
// checked by compiling a file whose `#ifndef` would `#error` without it, once
// per driver mode (-c, -ffreestanding).
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static const std::vector<std::string> candidates = {
    "./wvmcc", "../wvmcc", "./tests/wvmcc", "../tests/wvmcc",
    "../../wvmcc", "../../../wvmcc"
};

static std::string locate_wvmcc() {
    for (const auto& c : candidates) {
        if (std::FILE* f = std::fopen(c.c_str(), "r")) {
            std::fclose(f);
            return c;
        }
    }
    return {};
}

struct Result { int rc; std::string out; };

// Run `cmd`, capturing stdout and stderr together.
static Result run(const std::string& cmd) {
    Result r{127, {}};
    std::FILE* p = ::popen((cmd + " 2>&1").c_str(), "r");
    if (!p) return r;
    char buf[512];
    while (std::size_t n = std::fread(buf, 1, sizeof buf, p)) r.out.append(buf, n);
    int st = ::pclose(p);
    r.rc = (st == -1) ? 127 : (st >> 8);
    return r;
}

static void write(const std::string& path, const std::string& text) {
    std::ofstream(path) << text;
}

static bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

int main() {
    const std::string exe = locate_wvmcc();
    if (exe.empty()) {
        std::cerr << "cannot locate wvmcc\n";
        return 4;
    }
    int failures = 0;
    auto fail = [&](const std::string& what, const Result& r) {
        std::cerr << "FAIL: " << what << " (rc=" << r.rc << ")\n" << r.out << "\n";
        ++failures;
    };

    // --- Unknown options are errors, not silently dropped ------------------
    write("mdf_plain.c", "int main(void) { return 0; }\n");
    {
        Result r = run(exe + " --bogus -ffreestanding mdf_plain.c -o mdf_out.wasm");
        if (r.rc == 0 || !has(r.out, "unknown option '--bogus'")) fail("--bogus accepted", r);
        r = run(exe + " -Wall -ffreestanding mdf_plain.c -o mdf_out.wasm");
        if (r.rc == 0 || !has(r.out, "unknown option '-Wall'")) fail("-Wall accepted", r);
        r = run(exe + " -D");
        if (r.rc == 0 || !has(r.out, "-D requires a macro name")) fail("bare -D accepted", r);
        r = run(exe + " -U");
        if (r.rc == 0 || !has(r.out, "-U requires a macro name")) fail("bare -U accepted", r);
    }

    // --- -D / -U through -E -------------------------------------------------
    write("mdf_ifdef.c", "#ifdef FOO\nyes\n#else\nno\n#endif\n");
    write("mdf_expand.c", "[FOO]\n");
    {
        Result r = run(exe + " -E -DFOO=1 mdf_ifdef.c");
        if (r.rc != 0 || !has(r.out, "yes") || has(r.out, "no")) fail("-DFOO=1 not defined", r);
        r = run(exe + " -E mdf_ifdef.c");
        if (r.rc != 0 || !has(r.out, "no") || has(r.out, "yes")) fail("FOO defined without -D", r);
        r = run(exe + " -E -DFOO mdf_expand.c");
        if (r.rc != 0 || !has(r.out, "[1]")) fail("-DFOO is not 1", r);
        r = run(exe + " -E -D FOO=7 mdf_expand.c");
        if (r.rc != 0 || !has(r.out, "[7]")) fail("-D FOO=7 (separate) not 7", r);
        r = run(exe + " -E -DFOO= mdf_expand.c");
        if (r.rc != 0 || !has(r.out, "[]")) fail("-DFOO= not empty", r);
        r = run(exe + " -E '-DFOO=a b' mdf_expand.c");
        if (r.rc != 0 || !has(r.out, "[a b]")) fail("-DFOO with a spaced value", r);
        r = run(exe + " -E -DFOO=1 -UFOO mdf_ifdef.c");
        if (r.rc != 0 || !has(r.out, "no") || has(r.out, "yes")) fail("-DFOO -UFOO still defined", r);
        r = run(exe + " -E -UFOO -DFOO=1 mdf_ifdef.c");
        if (r.rc != 0 || !has(r.out, "yes") || has(r.out, "no")) fail("-UFOO -DFOO not defined", r);
        r = run(exe + " -E -DFOO=1 -U FOO mdf_ifdef.c");
        if (r.rc != 0 || !has(r.out, "no") || has(r.out, "yes")) fail("-U FOO (separate) still defined", r);
    }
    write("mdf_fn.c", "SQ(3)\n");
    {
        Result r = run(exe + " -E \"-DSQ(x)=((x)*(x))\" mdf_fn.c");
        if (r.rc != 0 || !has(r.out, "((3)*(3))")) fail("function-like -D", r);
    }
    // A -D is visible on line 1, before anything in the file.
    write("mdf_first.c", "#ifndef FOO\n#error not yet\n#endif\nok\n");
    {
        Result r = run(exe + " -E -DFOO mdf_first.c");
        if (r.rc != 0 || !has(r.out, "ok")) fail("-D not visible on line 1", r);
    }
    // A file-level #define after -U wins, and -U is not re-run for includes.
    write("mdf_inc.h", "INC_SEES_FOO\n");
    write("mdf_redef.c", "#define FOO 5\n#include \"mdf_inc.h\"\n[FOO]\n");
    {
        Result r = run(exe + " -E -UFOO mdf_redef.c");
        if (r.rc != 0 || !has(r.out, "[5]")) fail("-U undid a later #define", r);
    }

    // --- Protected names are refused with a diagnostic ---------------------
    {
        Result r = run(exe + " -E -D__STDC__=2 mdf_expand.c");
        if (r.rc == 0 || !has(r.out, "6.10.8p2") || !has(r.out, "-D '__STDC__=2'")) fail("-D__STDC__ accepted", r);
        r = run(exe + " -E -U__STDC__ mdf_expand.c");
        if (r.rc == 0 || !has(r.out, "6.10.8p2")) fail("-U__STDC__ accepted", r);
        r = run(exe + " -E -D=1 mdf_expand.c");
        if (r.rc == 0 || !has(r.out, "-D '=1'")) fail("-D=1 accepted", r);
    }

    // --- -D reaches the compile paths, not only -E ---------------------------
    write("mdf_guard.c", "#ifndef FOO\n#error FOO not defined\n#endif\nint main(void) { return 0; }\n");
    {
        Result r = run(exe + " -ffreestanding -DFOO mdf_guard.c -o mdf_out.wasm");
        if (r.rc != 0) fail("-D ignored on the -ffreestanding path", r);
        r = run(exe + " -ffreestanding mdf_guard.c -o mdf_out.wasm");
        if (r.rc == 0) fail("guard did not fire without -D (freestanding)", r);
        r = run(exe + " -c -DFOO mdf_guard.c -o mdf_out.o");
        if (r.rc != 0) fail("-D ignored on the -c path", r);
        r = run(exe + " -c mdf_guard.c -o mdf_out.o");
        if (r.rc == 0) fail("guard did not fire without -D (-c)", r);
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "macro-define-flags: ok\n";
    return 0;
}
