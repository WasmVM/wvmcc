// Functions marked __attribute__((wvmcc_signature)) are described
// in C terms in a `wvmcc.signatures` custom section (docs/object-format.md),
// for a tool that generates bindings to another language. Covered here:
//   - a `-c` object describes a marked definition under its export name and a
//     marked declaration under its C name, with strings, data pointers,
//     function pointers, an access(…) pair and widths/signedness spelled out;
//     an unmarked export in the same file is not described;
//   - a module linked from that object and a second TU given as source
//     carries both TUs' entries, in link order; so does a `-ffreestanding`
//     module of the second TU alone;
//   - negative control: the same sources without the attribute give no
//     section at all, so the checks above can fail;
//   - typedef-names inside a function type (a callback's parameters and
//     result, a pointer to a typedef'd function type) are spelled as the
//     types they name, at every depth, not as `?`;
//   - a marked definition with no export name, a static marked declaration
//     and an access(…) that does not name a pointer and an integer are errors
//     naming the function.
#include "link/ArchiveReader.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>{});
}

static void write(const std::string& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

using wvmcc::link::SignatureRecord;

// The entries of `path`'s wvmcc.signatures section, as the linker reads them;
// a record named "<unreadable>" when the file does not load.
static std::vector<SignatureRecord> signaturesOf(const std::string& path) {
    std::string err;
    auto mod = wvmcc::link::loadObjectFile(path, err);
    if (!mod) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return {{SignatureRecord::Exported, "<unreadable>", ""}};
    }
    return mod->signatures;
}

static std::string describe(const std::vector<SignatureRecord>& records) {
    std::string out;
    for (const auto& r : records) {
        out += std::to_string((int)r.kind) + " " + r.name + " " + r.signature + "\n";
    }
    return out;
}

static const char* kFirst =
    "__attribute__((wvmcc_signature)) extern double from_js(long when, _Bool flag);\n"
    "__attribute__((export_name(\"greet\"), wvmcc_signature, access(read_only, 2, 3)))\n"
    "int greet(const char *name, const void *buf, unsigned long len, int (*cb)(int)) {\n"
    "    return (int)from_js((long)len, name[0] == 'x') + cb(1) + ((const char *)buf)[0];\n"
    "}\n"
    "__attribute__((export_name(\"plain\"))) int plain(int a) { return a; }\n";

static const char* kSecond =
    "__attribute__((export_name(\"count\"), wvmcc_signature)) unsigned char count(char *s) {\n"
    "    return (unsigned char)s[0];\n"
    "}\n";

static const char* kTypedefs =
    "typedef unsigned long size_type;\n"
    "typedef void (*sink)(const char *);\n"
    "typedef const char *text;\n"
    "typedef int unary(int);\n"
    "__attribute__((export_name(\"each\"), wvmcc_signature))\n"
    "void each(void (*visit)(size_type, sink), text (*name)(void), void (*g)(unary *)) {}\n";

static const char* kGlue =
    "double from_js(long when, _Bool flag) { return flag ? (double)when : 0.0; }\n"
    "int main(void) { return 0; }\n";

// kFirst and kSecond with every wvmcc_signature removed.
static std::string unmarked(std::string text) {
    for (const std::string needle : {"wvmcc_signature, ", ", wvmcc_signature", "wvmcc_signature"}) {
        for (size_t at; (at = text.find(needle)) != std::string::npos;) {
            text.erase(at, needle.size());
        }
    }
    // `__attribute__(())` is left behind on from_js; drop it.
    for (size_t at; (at = text.find("__attribute__(()) ")) != std::string::npos;) {
        text.erase(at, std::string("__attribute__(()) ").size());
    }
    return text;
}

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";

    write("sig_first.c", kFirst);
    write("sig_second.c", kSecond);
    write("sig_glue.c", kGlue);

    // In source order: from_js is declared before greet is defined.
    const std::string first =
        "1 from_js f64(i64,b)\n"
        "0 greet i32(s,p,u64,Fi32(i32))@2:3\n";
    const std::string second = "0 count u8(s)\n";

    // The object.
    EXPECT(run(wvmcc + " -c sig_first.c -o sig_first.o") == 0, "-c the first TU");
    const std::string got = describe(signaturesOf("sig_first.o"));
    EXPECT(got == first, "the object describes greet and from_js, not plain");
    if (got != first) std::fprintf(stderr, "got:\n%s", got.c_str());

    // Typedef-names inside function types.
    write("sig_typedefs.c", kTypedefs);
    EXPECT(run(wvmcc + " -c sig_typedefs.c -o sig_typedefs.o") == 0, "-c the typedef TU");
    const std::string typedefs = describe(signaturesOf("sig_typedefs.o"));
    const std::string typedefsWant = "0 each v(Fv(u64,Fv(s)),Fs(),Fv(Fi32(i32)))\n";
    EXPECT(typedefs == typedefsWant, "typedef-names inside function types are resolved");
    if (typedefs != typedefsWant) std::fprintf(stderr, "got:\n%s", typedefs.c_str());

    // Linked: the object, then a source; the glue defines from_js and main.
    EXPECT(run(wvmcc + " sig_first.o sig_second.c sig_glue.c" + libc + " -o sig_linked.wasm") == 0,
           "link the object with two sources");
    const std::string linked = describe(signaturesOf("sig_linked.wasm"));
    EXPECT(linked == first + second, "the linked module carries both TUs' entries in link order");
    if (linked != first + second) std::fprintf(stderr, "got:\n%s", linked.c_str());

    // Freestanding.
    EXPECT(run(wvmcc + " -ffreestanding sig_second.c -o sig_free.wasm") == 0,
           "-ffreestanding the second TU");
    EXPECT(describe(signaturesOf("sig_free.wasm")) == second,
           "the freestanding module describes count");

    // Negative control: no attribute, no section.
    write("sig_first_un.c", unmarked(kFirst));
    write("sig_second_un.c", unmarked(kSecond));
    EXPECT(run(wvmcc + " sig_first_un.c sig_second_un.c sig_glue.c" + libc +
               " -o sig_unmarked.wasm") == 0,
           "link the unmarked sources");
    EXPECT(signaturesOf("sig_unmarked.wasm").empty(), "unmarked sources: no entries");
    EXPECT(slurp("sig_unmarked.wasm").find("wvmcc.signatures") == std::string::npos,
           "unmarked sources: no section");
    EXPECT(slurp("sig_linked.wasm").find("wvmcc.signatures") != std::string::npos,
           "marked sources: the section is there by name");

    // Errors.
    struct Bad { const char* file; const char* text; const char* expect; };
    const Bad bad[] = {
        {"sig_bad_noexport.c",
         "__attribute__((wvmcc_signature)) int hidden(int a) { return a; }\n",
         "'hidden': wvmcc_signature on a definition needs export_name"},
        {"sig_bad_static.c",
         "__attribute__((wvmcc_signature)) static int later(int a);\n"
         "int use(void) { return sizeof(&later) > 0; }\n",
         "'later': wvmcc_signature on a static declaration"},
        {"sig_bad_access.c",
         "__attribute__((export_name(\"f\"), wvmcc_signature, access(read_only, 1, 2)))\n"
         "int f(int a, const char *b) { return a + b[0]; }\n",
         "'f': access(1, 2) needs a data pointer and an integer length"},
        {"sig_bad_range.c",
         "__attribute__((export_name(\"g\"), wvmcc_signature, access(read_only, 1, 3)))\n"
         "int g(const char *a, int n) { return a[n]; }\n",
         "'g': access(1, 3) does not name two parameters of its 2"},
    };
    for (const Bad& b : bad) {
        write(b.file, b.text);
        const std::string err = std::string(b.file) + ".err";
        EXPECT(run(wvmcc + " -c " + b.file + " -o " + b.file + ".o 2> " + err) != 0, b.file);
        EXPECT(slurp(err).find(b.expect) != std::string::npos, b.expect);
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("signatures: ok");
    return 0;
}
