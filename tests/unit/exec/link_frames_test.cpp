// wvmcc#344: the shadow-stack frames reach the optimizer run on the linked
// module. A `-c` object carries them in a `wvmcc.frames` custom section, a TU
// linked from source hands them over in memory, and the linker declares them
// at the positions the merge gave their functions. Covered here, on the sret
// sample of the issue (main receives a struct from an inlined static mk):
//   - the object carries wvmcc.frames, and the linker reads back main's frame
//     (an i64 frame pointer, 48 bytes: t and the sret buffer);
//   - linked from source and from the .o, main keeps no mem[1] store, and the
//     program exits 12; an archive member's function (sum3, the same body,
//     called twice so it stays a function) keeps none either;
//   - negative control: the same .o with the section removed links to a main
//     that still stores to mem[1], so the check above can fail;
//   - a section of an unknown version is refused by name;
//   - several entries for one function (inline leaves a function with
//     several frames): the object's main given a second frame on another i64
//     local reads back with both and links (exits 12; that local is not a
//     real frame pointer, so what the optimizer does with it is not checked
//     here -- optimizations' own tests cover several frames); a
//     second entry on the same frame pointer is a link error naming the
//     object, which also shows the linker keeps every entry of a function.
// And optimizations#17, on the three-TU sample of optimizations#18 (h.c, g.c,
// m.c, each `-c -O2`, linked `-O2`; h and g are inlined into main, which then
// owns g's frame): main keeps no mem[1] store and exits 42. The control links
// the same objects with g.o's wvmcc.frames removed: main still stores.
#include "link/ArchiveReader.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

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

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>{});
}

static const char* kSample =
    "struct S { long x, y, z; };\n"
    "static struct S mk(long a) { struct S s = {a, a + 1, a + 2}; return s; }\n"
    "int main(void) { struct S t = mk(3); return (int)(t.x + t.y + t.z); }\n";

// The archive member: sum3 has the sample's body; main calls it twice.
static const char* kMember =
    "struct S { long x, y, z; };\n"
    "static struct S mk(long a) { struct S s = {a, a + 1, a + 2}; return s; }\n"
    "long sum3(long a) { struct S t = mk(a); return t.x + t.y + t.z; }\n";
static const char* kMemberMain =
    "long sum3(long);\n"
    "int main(void) { return (int)(sum3(3) - sum3(1)); }\n";

// mem[1] stores in the function the name section calls `func`; -1 when the
// module does not decode or has no such function.
static int stackStores(const std::string& path, const std::string& func = "main") {
    try {
        std::istringstream in(slurp(path), std::ios::binary);
        WasmVM::WasmModule m = WasmVM::module_decode(in);
        WasmVM::index_t imports = 0;
        for (const auto& imp : m.imports)
            if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++imports;
        for (const auto& [idx, name] : m.names.funcs) {
            if (name != func || idx < imports || idx - imports >= m.funcs.size()) continue;
            int n = 0;
            for (const auto& instr : m.funcs[idx - imports].body) {
                const auto op = instr.opcode;
                if (op < WasmVM::Opcode::I32_store || op > WasmVM::Opcode::I64_store32) continue;
                if (const auto* ma = std::get_if<WasmVM::WasmInstr::MemArg>(&instr.imm))
                    if (ma->memidx == 1) ++n;
            }
            return n;
        }
    } catch (const std::exception& e) {
        std::cerr << path << ": " << e.what() << "\n";
    }
    return -1;
}

static void putULEB(std::string& out, uint64_t v) {
    do {
        uint8_t b = v & 0x7f;
        v >>= 7;
        out.push_back((char)(v ? (b | 0x80) : b));
    } while (v);
}

// A `wvmcc.frames` custom section (version 1) holding `frames`.
static std::string framesSection(const std::vector<wvmcc::link::FrameRecord>& frames) {
    std::string body;
    putULEB(body, 1);
    putULEB(body, frames.size());
    for (const auto& fr : frames) {
        putULEB(body, fr.func);
        putULEB(body, fr.framePointer);
        putULEB(body, fr.frameSize);
        putULEB(body, fr.objects.size());
        for (const auto& [offset, size] : fr.objects) {
            putULEB(body, offset);
            putULEB(body, size);
        }
    }
    std::string payload;
    putULEB(payload, std::string("wvmcc.frames").size());
    payload += "wvmcc.frames";
    payload += body;
    std::string section(1, '\0');
    putULEB(section, payload.size());
    return section + payload;
}

// `bytes` with the custom section `name` taken out (empty if it has none).
static std::string withoutSection(const std::string& bytes, const std::string& name) {
    auto uleb = [&](size_t& p, uint64_t& v) {
        v = 0;
        for (int shift = 0; p < bytes.size() && shift < 64; shift += 7) {
            const uint8_t b = (uint8_t)bytes[p++];
            v |= uint64_t(b & 0x7f) << shift;
            if (!(b & 0x80)) return true;
        }
        return false;
    };
    size_t pos = 8;
    while (pos < bytes.size()) {
        const size_t start = pos;
        const uint8_t id = (uint8_t)bytes[pos++];
        uint64_t size = 0;
        if (!uleb(pos, size)) return "";
        const size_t end = pos + (size_t)size;
        if (id == 0) {
            size_t p = pos;
            uint64_t len = 0;
            if (uleb(p, len) && bytes.compare(p, (size_t)len, name) == 0 && len == name.size())
                return bytes.substr(0, start) + bytes.substr(end);
        }
        pos = end;
    }
    return "";
}

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libc = " -L " RUNTIME_LIBDIR " -lc";
    std::ofstream("t344.c") << kSample;
    EXPECT(run(wvmcc + " -O2 -c t344.c -o t344.o") == 0, "-c");

    // The object carries the section, and main's frame reads back.
    const std::string object = slurp("t344.o");
    EXPECT(object.find("wvmcc.frames") != std::string::npos, "the object carries wvmcc.frames");
    std::string err;
    auto loaded = wvmcc::link::loadObjectFile("t344.o", err);
    EXPECT(loaded.has_value(), "the object loads");
    bool mainFrame = false;
    if (loaded) {
        WasmVM::index_t imports = 0;
        for (const auto& imp : loaded->module.imports)
            if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++imports;
        for (const auto& fr : loaded->frames) {
            auto name = loaded->module.names.funcs.find(imports + fr.func);
            if (name == loaded->module.names.funcs.end() || name->second != "main") continue;
            const auto& f = loaded->module.funcs.at(fr.func);
            const size_t params = loaded->module.types.at(f.typeidx).func().params.size();
            mainFrame = fr.framePointer >= params &&
                        fr.framePointer - params < f.locals.size() &&
                        f.locals[fr.framePointer - params].kind == WasmVM::ValueType::i64 &&
                        fr.frameSize == 48 && fr.objects.size() == 2;
        }
    }
    EXPECT(mainFrame, "main's frame: an i64 frame pointer, 48 bytes, two objects");

    // Several entries for one function. main gets a second frame, on another
    // i64 local of it (no objects), then one on its own frame pointer.
    bool twoFramesBuilt = false;
    if (loaded) {
        WasmVM::index_t imports = 0;
        for (const auto& imp : loaded->module.imports)
            if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++imports;
        const wvmcc::link::FrameRecord* own = nullptr;
        for (const auto& fr : loaded->frames) {
            auto name = loaded->module.names.funcs.find(imports + fr.func);
            if (name != loaded->module.names.funcs.end() && name->second == "main") own = &fr;
        }
        if (own) {
            const auto& f = loaded->module.funcs.at(own->func);
            const size_t params = loaded->module.types.at(f.typeidx).func().params.size();
            std::optional<uint32_t> other;
            for (size_t l = 0; l < f.locals.size() && !other; ++l) {
                if (f.locals[l].kind == WasmVM::ValueType::i64 && params + l != own->framePointer)
                    other = (uint32_t)(params + l);
            }
            EXPECT(other.has_value(), "main has a second i64 local for a second frame");
            if (other) {
                const std::string base = withoutSection(object, "wvmcc.frames");
                auto two = loaded->frames;
                two.push_back({own->func, *other, 0, {}});
                std::ofstream("t344_two.o", std::ios::binary) << base + framesSection(two);
                auto same = loaded->frames;
                same.push_back({own->func, own->framePointer, own->frameSize, {}});
                std::ofstream("t344_same.o", std::ios::binary) << base + framesSection(same);
                twoFramesBuilt = !base.empty();

                std::string err2;
                auto back = wvmcc::link::loadObjectFile("t344_two.o", err2);
                size_t mainEntries = 0;
                if (back) {
                    for (const auto& fr : back->frames) mainEntries += fr.func == own->func;
                }
                EXPECT(mainEntries == 2, "the reader returns both of main's entries");
            }
        }
    }
    EXPECT(twoFramesBuilt, "objects with two frames for main were written");
    EXPECT(run(wvmcc + " -O2 t344_two.o" + libc + " -o t344_two.wasm") == 0,
           "link the object with two frames for main");
    EXPECT(run(wvmcc + " -O2 t344_same.o" + libc + " -o t344_same.wasm 2> t344_same.err") != 0,
           "link refuses two frames of main on one frame pointer");
    {
        const std::string msg = slurp("t344_same.err");
        EXPECT(msg.find("t344_same.o") != std::string::npos &&
                   msg.find("names a frame pointer another of its frames names") != std::string::npos,
               "the error names the object and the shared frame pointer");
        if (failures) std::cerr << "link stderr: " << msg;
    }

    // From source, from the object, from an archive member.
    EXPECT(run(wvmcc + " -O2 t344.c" + libc + " -o t344_src.wasm") == 0, "link from source");
    EXPECT(run(wvmcc + " -O2 t344.o" + libc + " -o t344_obj.wasm") == 0, "link the object");
    std::ofstream("t344_member.c") << kMember;
    std::ofstream("t344_mmain.c") << kMemberMain;
    EXPECT(run(wvmcc + " -O2 -c t344_member.c -o t344_member.o") == 0, "-c the member");
    EXPECT(run(std::string("'") + WASMVM_AR_EXE + "' create libt344.a t344_member.o") == 0,
           "archive");
    EXPECT(run(wvmcc + " -O2 t344_mmain.c -L . -lt344" + libc + " -o t344_ar.wasm") == 0,
           "link the archive member");
    EXPECT(stackStores("t344_src.wasm") == 0, "from source: main keeps no mem[1] store");
    EXPECT(stackStores("t344_obj.wasm") == 0, "from the object: main keeps no mem[1] store");
    EXPECT(stackStores("t344_ar.wasm", "sum3") == 0,
           "from the archive: sum3 keeps no mem[1] store");

    // Negative control: without the section main still stores to mem[1].
    const std::string stripped = withoutSection(object, "wvmcc.frames");
    EXPECT(!stripped.empty() && stripped.size() < object.size(), "the section can be removed");
    std::ofstream("t344_nf.o", std::ios::binary) << stripped;
    EXPECT(run(wvmcc + " -O2 t344_nf.o" + libc + " -o t344_nf.wasm") == 0,
           "link the object without wvmcc.frames");
    EXPECT(stackStores("t344_nf.wasm") > 0,
           "without wvmcc.frames main still stores to mem[1]");

    // A version this linker does not read is refused by name.
    const size_t at = object.find("wvmcc.frames");
    if (at != std::string::npos) {
        std::string bad = object;
        bad[at + std::string("wvmcc.frames").size()] = 2;   // version 1 -> 2
        std::ofstream("t344_bad.o", std::ios::binary) << bad;
        EXPECT(run(wvmcc + " -O2 t344_bad.o" + libc + " -o t344_bad.wasm 2> t344_bad.err") != 0,
               "link refuses wvmcc.frames version 2");
        const std::string msg = slurp("t344_bad.err");
        EXPECT(msg.find("t344_bad.o") != std::string::npos &&
                   msg.find("wvmcc.frames section has version 2") != std::string::npos,
               "the error names the object and the version");
        if (failures) std::cerr << "link stderr: " << msg;
    }

    // optimizations#17: the three-TU sample.
    std::ofstream("t17_h.c") << "void h(long *p) { *p += 1; }\n";
    std::ofstream("t17_g.c") << "void h(long *p);\nlong g(long a) { long x = a; h(&x); return x; }\n";
    std::ofstream("t17_m.c") << "long g(long);\nint main(void) { return (int)g(41); }\n";
    for (const char* tu : {"t17_h", "t17_g", "t17_m"}) {
        EXPECT(run(wvmcc + " -O2 -c " + tu + ".c -o " + tu + ".o") == 0, "-c the three-TU sample");
    }
    EXPECT(run(wvmcc + " -O2 t17_h.o t17_g.o t17_m.o" + libc + " -o t17.wasm") == 0,
           "link the three-TU sample");
    EXPECT(stackStores("t17.wasm") == 0, "three TUs: main keeps no mem[1] store");
    const std::string gObject = slurp("t17_g.o");
    const std::string gStripped = withoutSection(gObject, "wvmcc.frames");
    EXPECT(!gStripped.empty() && gStripped.size() < gObject.size(), "g.o's section can be removed");
    std::ofstream("t17_g_nf.o", std::ios::binary) << gStripped;
    EXPECT(run(wvmcc + " -O2 t17_h.o t17_g_nf.o t17_m.o" + libc + " -o t17_nf.wasm") == 0,
           "link the three-TU sample without g's frame");
    EXPECT(stackStores("t17_nf.wasm") > 0, "three TUs without g's frame: main still stores");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t17.wasm") == 42, "three TUs: exits 42");
    EXPECT(run(vm + "t17_nf.wasm") == 42, "three TUs without g's frame: exits 42");
    EXPECT(run(vm + "t344_src.wasm") == 12, "from source: exits 12");
    EXPECT(run(vm + "t344_obj.wasm") == 12, "from the object: exits 12");
    EXPECT(run(vm + "t344_ar.wasm") == 6, "from the archive: exits 6");
    EXPECT(run(vm + "t344_nf.wasm") == 12, "without the section: exits 12");
    EXPECT(run(vm + "t344_two.wasm") == 12, "with two frames for main: exits 12");
#endif

    for (const char* f : {"t344.c", "t344.o", "t344_member.c", "t344_mmain.c", "t344_member.o", "t344_nf.o", "t344_bad.o", "t344_bad.err",
                          "libt344.a", "t344_src.wasm", "t344_obj.wasm", "t344_ar.wasm",
                          "t344_nf.wasm", "t344_bad.wasm", "t344_two.o", "t344_same.o",
                          "t344_same.err", "t344_two.wasm", "t344_same.wasm", "t17_h.c",
                          "t17_g.c", "t17_m.c", "t17_h.o", "t17_g.o", "t17_m.o", "t17_g_nf.o",
                          "t17.wasm", "t17_nf.wasm"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    constexpr int kSkip = 77;
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return kSkip;
#else
    std::cout << "all link-frames tests passed\n";
    return 0;
#endif
}
