// #333: `struct __attribute__((wvmcc_memspace(N))) tag { ... }` claims that
// every object of the type lives in linear memory N. This test inspects the
// emitted module structurally and the diagnostics; running the code under
// wasmvm is tests/unit/exec/memspace_claim_run_test.cpp.
//
// Checked here:
//   - an access through a pointer to a claimed struct (`->`, `(*p).m`,
//     `p[i].m`, nested and array members, stores, compound assignment, a
//     whole-struct copy) is a direct load/store on memory N, with no tag
//     dispatch; through a typedef or a const-qualified pointer too
//   - unclaimed, scalar and `&p->m` pointers still dispatch
//   - --check-memory-claims adds one tag check (one `unreachable`) per access
//   - a claim declares memory N for the TU (freestanding: defines it;
//     linkable: imports env.__memory_N)
//   - each compile-time error, and the legal forms next to it
//   - #337: a claim for memory 0 — direct mem[0] access with the tag masked
//     off, one tag check under --check-memory-claims, no extra memory, and
//     its placement rules (file-scope/static yes, automatic no)
//   - #336: a claim on a scalar typedef — plain dereference, indexing, a
//     store, compound assignment, `++`, a cast and pointer arithmetic through
//     a pointer to it load/store memory N directly (also through a const or
//     re-typedef'd name, and a block-scope typedef), conversion to and from
//     the unclaimed pointer type is silent, --check-memory-claims checks each
//     access, and its compile-time errors (where the attribute may appear,
//     conflicting claims, one name per declaration, the #333 placement and
//     by-value rules, embedding in a struct)
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <WasmVM.hpp>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/Semantic.hpp"
#include "codegen/ModuleCodegen.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;
using namespace wvmcc::codegen;

struct CompileResult {
    WasmVM::WasmModule module;
    std::vector<wvmcc::Diagnostic> diags;   // parser + semantic + codegen
};

static CompileResult compile(const std::string& src, CompileMode mode = CompileMode::Freestanding,
                             bool check = false) {
    const std::string fname = "temp_memspace_claim_test.c";
    { std::ofstream(fname) << src; }
    Preprocessor pp;
    pp.open(fname);
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    Semantic sem(tu, false);
    sem.run(parser.getDiagnosticsRef());
    CompileResult r;
    r.diags = parser.getDiagnosticsRef();
    ModuleCodegen codegen(sem);
    codegen.setCompileMode(mode);
    codegen.setCheckMemoryClaims(check);
    r.module = codegen.generate(tu);
    for (const auto& d : codegen.getDiagnostics()) r.diags.push_back(d);
    std::remove(fname.c_str());
    return r;
}

static int failures = 0;
static void expect(bool cond, const std::string& what) {
    if (!cond) { std::cerr << "FAIL: " << what << "\n"; ++failures; }
}

static bool hasError(const std::vector<wvmcc::Diagnostic>& diags, const std::string& needle = "") {
    for (const auto& d : diags)
        if (d.severity == wvmcc::Diagnostic::Severity::Error
            && (needle.empty() || d.message.find(needle) != std::string::npos)) return true;
    return false;
}

static const WasmVM::WasmFunc* exportedFunc(const WasmVM::WasmModule& m, const std::string& name) {
    size_t imported = 0;
    for (const auto& imp : m.imports)
        if (std::holds_alternative<WasmVM::index_t>(imp.desc)) ++imported;
    for (const auto& ex : m.exports)
        if (ex.name == name && ex.desc == WasmVM::WasmExport::DescType::func)
            return &m.funcs.at(ex.index - imported);
    return nullptr;
}

struct Shape {
    int ifs = 0, unreachables = 0, ands = 0;
    std::vector<WasmVM::index_t> memidxs;   // of every load/store, in order
};

static Shape shape(const WasmVM::WasmFunc& f) {
    Shape s;
    for (const auto& instr : f.body) {
        if (instr.opcode == WasmVM::Opcode::If) ++s.ifs;
        if (instr.opcode == WasmVM::Opcode::Unreachable) ++s.unreachables;
        if (instr.opcode == WasmVM::Opcode::I64_and) ++s.ands;
        if (auto* ma = std::get_if<WasmVM::WasmInstr::MemArg>(&instr.imm)) s.memidxs.push_back(ma->memidx);
    }
    return s;
}

static bool allIn(const Shape& s, WasmVM::index_t m) {
    if (s.memidxs.empty()) return false;
    for (auto x : s.memidxs) if (x != m) return false;
    return true;
}

static const char* kAccess = R"(
typedef unsigned long long u64;
struct __attribute__((wvmcc_memspace(4))) H {
    u64 a; u64 b; u64 arr[4];
    struct __attribute__((wvmcc_memspace(4))) In { u64 x; } in;
    unsigned bf : 5;
};
struct __attribute__((wvmcc_memspace(1))) L { u64 a; };
struct U { u64 a; };
typedef struct H HT;
__attribute__((export_name("arrow"))) u64 arrow(struct H *p) { return p->b; }
__attribute__((export_name("deref_dot"))) u64 deref_dot(struct H *p) { return (*p).b; }
__attribute__((export_name("nested"))) u64 nested(struct H *p) { return p->in.x; }
__attribute__((export_name("member_arr"))) u64 member_arr(struct H *p, int i) { return p->arr[i]; }
__attribute__((export_name("ptr_idx"))) u64 ptr_idx(struct H *p, int i) { return p[i].a; }
__attribute__((export_name("store"))) void store(struct H *p, u64 v) { p->a = v; }
__attribute__((export_name("compound"))) void compound(struct H *p) { p->a += 3; p->b++; }
__attribute__((export_name("bitfield"))) void bitfield(struct H *p) { p->bf = 7; }
__attribute__((export_name("copy"))) void copy(struct H *d, struct H *s) { *d = *s; }
__attribute__((export_name("typedef_ptr"))) u64 typedef_ptr(HT *p) { return p->a; }
__attribute__((export_name("const_ptr"))) u64 const_ptr(const struct H *p) { return p->a; }
__attribute__((export_name("mem1"))) u64 mem1(struct L *p) { return p->a; }
__attribute__((export_name("unclaimed"))) u64 unclaimed(struct U *p) { return p->a; }
__attribute__((export_name("scalar"))) u64 scalar(u64 *p) { return *p; }
__attribute__((export_name("field_addr"))) u64 field_addr(struct H *p) { u64 *q = &p->b; return *q; }
)";

// #337: a claim for memory 0.
static const char* kZero = R"(
typedef unsigned long long u64;
struct __attribute__((wvmcc_memspace(0))) Z { u64 a; u64 b; };
struct U { u64 a; u64 b; };
__attribute__((export_name("z_load"))) u64 z_load(struct Z *p) { return p->b; }
__attribute__((export_name("z_store"))) void z_store(struct Z *p, u64 v) { p->a = v; }
__attribute__((export_name("z_idx"))) u64 z_idx(struct Z *p, int i) { return p[i].a; }
__attribute__((export_name("z_copy"))) void z_copy(struct Z *d, struct Z *s) { *d = *s; }
__attribute__((export_name("u_load"))) u64 u_load(struct U *p) { return p->b; }
)";

// #336: a claim on a scalar typedef.
static const char* kScalar = R"(
typedef unsigned long long u64;
typedef unsigned short u16;
typedef u64 __attribute__((wvmcc_memspace(4))) W;
typedef u16 __attribute__((wvmcc_memspace(4))) H16;
typedef const W CW;
typedef W W2;
__attribute__((export_name("s_deref"))) u64 s_deref(W *p) { return *p; }
__attribute__((export_name("s_idx"))) u64 s_idx(W *p, int i) { return p[i]; }
__attribute__((export_name("s_store"))) void s_store(W *p, int i) { p[i] = 0; }
__attribute__((export_name("s_compound"))) void s_compound(W *p) { *p += 3; }
__attribute__((export_name("s_incr"))) void s_incr(W *p) { (*p)++; }
__attribute__((export_name("s_cast"))) u64 s_cast(u64 a) { return *(W *)a; }
__attribute__((export_name("s_arith"))) u64 s_arith(W *p) { return *(p + 1); }
__attribute__((export_name("s_u16"))) u16 s_u16(const H16 *p, int i) { return p[i]; }
__attribute__((export_name("s_const"))) u64 s_const(CW *p) { return *p; }
__attribute__((export_name("s_retypedef"))) u64 s_retypedef(W2 *p) { return *p; }
__attribute__((export_name("s_block"))) u64 s_block(u64 a) {
    typedef u64 __attribute__((wvmcc_memspace(4))) BW;
    return *(BW *)a;
}
__attribute__((export_name("s_plain"))) u64 s_plain(u64 *p) { return *p; }
__attribute__((export_name("s_conv"))) u64 s_conv(u64 *q) { W *p = q; u64 *r = p; return *r; }
)";

int main() {
    // ── #336: scalar typedef claims ───────────────────────────────────────
    {
        auto r = compile(kScalar);
        expect(!hasError(r.diags), "scalar claims compile without error (incl. W* <-> u64* conversions)");
        for (const char* name : {"s_deref", "s_idx", "s_store", "s_compound", "s_incr", "s_cast", "s_arith",
                                 "s_u16", "s_const", "s_retypedef", "s_block"}) {
            auto f = exportedFunc(r.module, name);
            expect(f != nullptr, std::string(name) + ": exported");
            if (!f) continue;
            auto s = shape(*f);
            expect(s.ifs == 0, std::string(name) + ": no tag dispatch");
            expect(allIn(s, 4), std::string(name) + ": every load/store is on memory 4");
        }
        // Positive control: an unclaimed scalar pointer, and one converted
        // back from a claimed pointer, still dispatch.
        for (const char* name : {"s_plain", "s_conv"}) {
            auto f = exportedFunc(r.module, name);
            expect(f != nullptr, std::string(name) + ": exported");
            if (!f) continue;
            auto s = shape(*f);
            expect(s.ifs > 0 && s.memidxs.size() > 1, std::string(name) + ": still tag-dispatched");
        }
        int mems = 0;
        for (const auto& m : r.module.mems) { (void)m; ++mems; }
        expect(mems == 5, "freestanding: a memory-4 scalar claim alone defines mem[2..4]");

        auto c = compile(kScalar, CompileMode::Freestanding, /*check=*/true);
        expect(!hasError(c.diags), "scalar claims compile in check mode");
        for (const char* name : {"s_deref", "s_idx", "s_store", "s_u16"}) {
            auto f = exportedFunc(c.module, name);
            if (!f) { expect(false, std::string(name) + ": exported (check mode)"); continue; }
            auto s = shape(*f);
            expect(s.ifs == 1 && s.unreachables == 1, std::string(name) + ": exactly one tag check");
            expect(allIn(s, 4), std::string(name) + ": checked access is on memory 4");
        }
        if (auto f = exportedFunc(c.module, "s_compound")) {
            auto s = shape(*f);
            expect(s.ifs == 2 && s.unreachables == 2, "s_compound: one tag check for the load, one for the store");
        } else expect(false, "s_compound: exported (check mode)");

        auto z = compile("typedef unsigned long long u64;\n"
                         "typedef u64 __attribute__((wvmcc_memspace(0))) Z;\n"
                         "__attribute__((export_name(\"z\"))) u64 z(Z *p) { return *p; }\n");
        expect(!hasError(z.diags), "memory-0 scalar claim compiles");
        if (auto f = exportedFunc(z.module, "z")) {
            auto s = shape(*f);
            expect(s.ifs == 0 && allIn(s, 0) && s.ands > 0, "z: memory-0 scalar claim loads mem[0], tag masked");
        } else expect(false, "z: exported");
        int zm = 0;
        for (const auto& m : z.module.mems) { (void)m; ++zm; }
        expect(zm == 2, "freestanding: a memory-0 scalar claim defines no extra memory");

        auto l = compile("typedef unsigned long long u64;\n"
                         "typedef u64 __attribute__((wvmcc_memspace(3))) W3;\n"
                         "u64 f(W3 *p) { return *p; }\n", CompileMode::Linkable);
        expect(!hasError(l.diags), "linkable scalar claim compiles");
        bool m3 = false, m4 = false;
        for (const auto& imp : l.module.imports) {
            if (imp.module != "env" || !std::holds_alternative<WasmVM::MemType>(imp.desc)) continue;
            m3 |= imp.name == "__memory_3";
            m4 |= imp.name == "__memory_4";
        }
        expect(m3 && !m4, "linkable: a memory-3 scalar claim imports env.__memory_3, not __memory_4");
    }

    // ── Access forms ──────────────────────────────────────────────────────
    {
        auto r = compile(kAccess);
        expect(!hasError(r.diags), "access forms compile without error");
        for (const char* name : {"arrow", "deref_dot", "nested", "member_arr", "ptr_idx", "store",
                                 "compound", "bitfield", "copy", "typedef_ptr", "const_ptr"}) {
            auto f = exportedFunc(r.module, name);
            expect(f != nullptr, std::string(name) + ": exported");
            if (!f) continue;
            auto s = shape(*f);
            expect(s.ifs == 0, std::string(name) + ": no tag dispatch");
            expect(allIn(s, 4), std::string(name) + ": every load/store is on memory 4");
        }
        if (auto f = exportedFunc(r.module, "mem1")) {
            auto s = shape(*f);
            expect(s.ifs == 0 && allIn(s, 1), "mem1: a memory-1 claim loads memory 1 directly");
        } else expect(false, "mem1: exported");
        // Positive control for the shape check: these still dispatch.
        for (const char* name : {"unclaimed", "scalar", "field_addr"}) {
            auto f = exportedFunc(r.module, name);
            expect(f != nullptr, std::string(name) + ": exported");
            if (!f) continue;
            auto s = shape(*f);
            expect(s.ifs > 0 && s.memidxs.size() > 1, std::string(name) + ": still tag-dispatched");
        }
        int mems = 0;
        for (const auto& m : r.module.mems) { (void)m; ++mems; }
        expect(mems == 5, "freestanding: the memory-4 claim alone defines mem[2..4]");
    }

    // ── --check-memory-claims ─────────────────────────────────────────────
    {
        auto r = compile(kAccess, CompileMode::Freestanding, /*check=*/true);
        expect(!hasError(r.diags), "check mode compiles without error");
        for (const char* name : {"arrow", "store", "typedef_ptr", "mem1"}) {
            auto f = exportedFunc(r.module, name);
            if (!f) { expect(false, std::string(name) + ": exported"); continue; }
            auto s = shape(*f);
            expect(s.ifs == 1 && s.unreachables == 1, std::string(name) + ": exactly one tag check");
        }
    }

    // ── #337: a claim for memory 0 ────────────────────────────────────────
    {
        auto r = compile(kZero);
        expect(!hasError(r.diags), "memory-0 claim compiles without error");
        for (const char* name : {"z_load", "z_store", "z_idx", "z_copy"}) {
            auto f = exportedFunc(r.module, name);
            expect(f != nullptr, std::string(name) + ": exported");
            if (!f) continue;
            auto s = shape(*f);
            expect(s.ifs == 0, std::string(name) + ": no tag dispatch");
            expect(allIn(s, 0), std::string(name) + ": every load/store is on memory 0");
            expect(s.ands > 0, std::string(name) + ": the tag is masked off");
        }
        // Positive control: the same struct without the claim dispatches.
        if (auto f = exportedFunc(r.module, "u_load")) {
            auto s = shape(*f);
            expect(s.ifs > 0 && s.memidxs.size() > 1, "u_load: unclaimed twin still tag-dispatched");
        } else expect(false, "u_load: exported");
        int mems = 0;
        for (const auto& m : r.module.mems) { (void)m; ++mems; }
        expect(mems == 2, "freestanding: a memory-0 claim defines no memory beyond mem[0..1]");

        auto c = compile(kZero, CompileMode::Freestanding, /*check=*/true);
        expect(!hasError(c.diags), "memory-0 claim compiles in check mode");
        for (const char* name : {"z_load", "z_store"}) {
            auto f = exportedFunc(c.module, name);
            if (!f) { expect(false, std::string(name) + ": exported (check mode)"); continue; }
            auto s = shape(*f);
            expect(s.ifs == 1 && s.unreachables == 1, std::string(name) + ": exactly one tag check");
            expect(allIn(s, 0), std::string(name) + ": checked access is on memory 0");
        }
    }

    // ── Linkable: the claim imports the memory ────────────────────────────
    {
        auto r = compile("struct __attribute__((wvmcc_memspace(3))) S { long a; };\n"
                         "long f(struct S *p) { return p->a; }\n",
                         CompileMode::Linkable);
        expect(!hasError(r.diags), "linkable compiles without error");
        bool m2 = false, m3 = false, m4 = false;
        for (const auto& imp : r.module.imports) {
            if (imp.module != "env" || !std::holds_alternative<WasmVM::MemType>(imp.desc)) continue;
            m2 |= imp.name == "__memory_2";
            m3 |= imp.name == "__memory_3";
            m4 |= imp.name == "__memory_4";
        }
        expect(m2 && m3 && !m4, "linkable: a memory-3 claim imports env.__memory_2 and __memory_3 only");
    }

    // ── Compile-time errors (each next to a legal form) ───────────────────
    const std::string H = "struct __attribute__((wvmcc_memspace(4))) H { long a; };\n";
    const std::string Z0 = "struct __attribute__((wvmcc_memspace(0))) Z { long a; };\n";
    const std::string W = "typedef unsigned long u64;\ntypedef u64 __attribute__((wvmcc_memspace(4))) W;\n";
    struct Case { const char* what; std::string src; const char* error; };   // error == nullptr: legal
    const Case cases[] = {
        {"index above 14", "struct __attribute__((wvmcc_memspace(15))) X { int a; };", "must be in 0..14"},
        {"index 0", "struct __attribute__((wvmcc_memspace(0))) X { int a; };", nullptr},
        {"no index", "struct __attribute__((wvmcc_memspace)) X { int a; };", "requires an integer"},
        {"claim on a bodyless reference", H + "struct __attribute__((wvmcc_memspace(4))) H *q;",
         "only on a struct or union definition"},
        {"automatic object of a memory-4 type", H + "long f(void) { struct H x; x.a = 1; return x.a; }",
         "would live in memory 1"},
        {"static local of a memory-4 type", H + "long f(void) { static struct H x; return x.a; }",
         "would live in memory 0"},
        {"file-scope object of a memory-4 type", H + "struct H g;", "would live in memory 0"},
        {"object placed in another memory", H + "__attribute__((wvmcc_memidx(3))) struct H g;",
         "would live in memory 3"},
        {"object placed in the claimed memory", H + "__attribute__((wvmcc_memidx(4))) struct H g;", nullptr},
        {"array of a memory-4 type", H + "long f(void) { struct H a[2]; return a[0].a; }",
         "would live in memory 1"},
        {"automatic object of a memory-1 type",
         "struct __attribute__((wvmcc_memspace(1))) L { long a; };\n"
         "long f(void) { struct L x; x.a = 1; return x.a; }", nullptr},
        {"file-scope object of a memory-1 type",
         "struct __attribute__((wvmcc_memspace(1))) L { long a; };\nstruct L g;", "would live in memory 0"},
        {"extern declaration", H + "extern struct H e;", nullptr},
        {"parameter by value", H + "long f(struct H x) { return x.a; }", "passed or returned by value"},
        {"return by value", H + "struct H f(void);", "passed or returned by value"},
        {"pointer parameter", H + "long f(struct H *p) { return p->a; }", nullptr},
        {"member claimed for another memory",
         H + "struct __attribute__((wvmcc_memspace(3))) O { struct H h; };", "embeds a member"},
        {"member claimed for the same memory",
         H + "struct __attribute__((wvmcc_memspace(4))) O { struct H h; };", nullptr},
        {"unclaimed struct with members for two memories",
         "struct __attribute__((wvmcc_memspace(4))) A { int a; };\n"
         "struct __attribute__((wvmcc_memspace(3))) B { int b; };\n"
         "struct C { struct A a; struct B b; };", "different memories"},
        {"unclaimed struct embedding a claimed one, as a local",
         H + "struct O { struct H h; };\nlong f(void) { struct O o; return o.h.a; }", "would live in memory 1"},
        {"typedef of a claimed type, as a local",
         H + "typedef struct H HT;\nlong f(void) { HT x; return x.a; }", "would live in memory 1"},
        {"compound literal of a memory-4 type", H + "long f(void) { return (struct H){1}.a; }",
         "compound literal"},
        {"forward declaration, then the claimed definition",
         "struct H;\nlong f(struct H *p);\n" + H + "long f(struct H *p) { return p->a; }", nullptr},
        // #337: memory 0. Z0 is the claimed type.
        {"file-scope object of a memory-0 type", Z0 + "struct Z g;\nlong f(void) { return g.a; }", nullptr},
        {"static local of a memory-0 type", Z0 + "long f(void) { static struct Z x; return x.a; }", nullptr},
        {"file-scope array of a memory-0 type", Z0 + "struct Z arr[4];", nullptr},
        {"automatic object of a memory-0 type", Z0 + "long f(void) { struct Z x; x.a = 1; return x.a; }",
         "would live in memory 1"},
        {"file-scope compound literal of a memory-0 type", Z0 + "struct Z *gp = &(struct Z){1};", nullptr},
        {"compound literal of a memory-0 type in a function", Z0 + "long f(void) { return (struct Z){1}.a; }",
         "compound literal"},
        {"memory-0 object placed in another memory", Z0 + "__attribute__((wvmcc_memidx(3))) struct Z g;",
         "would live in memory 3"},
        {"memory-0 parameter by value", Z0 + "long f(struct Z x) { return x.a; }", "passed or returned by value"},
        {"memory-0 return by value", Z0 + "struct Z f(void);", "passed or returned by value"},
        {"unclaimed struct embedding a memory-0 one, as a local",
         Z0 + "struct O { struct Z z; };\nlong f(void) { struct O o; return o.z.a; }", "would live in memory 1"},
        {"unclaimed struct embedding a memory-0 one, at file scope",
         Z0 + "struct O { struct Z z; };\nstruct O g;", nullptr},
        {"unclaimed struct with members for memories 0 and 4",
         Z0 + H + "struct C { struct Z z; struct H h; };", "different memories"},
        {"memory-4 type embedding a memory-0 member",
         Z0 + "struct __attribute__((wvmcc_memspace(4))) O { struct Z z; };", "embeds a member"},
        {"memory-0 type embedding a memory-0 member",
         Z0 + "struct __attribute__((wvmcc_memspace(0))) O { struct Z z; };", nullptr},
        // #336: scalar typedef claims. W is claimed for memory 4.
        {"scalar claim: typedef of a scalar", W, nullptr},
        {"scalar claim: attribute before the specifiers",
         "typedef unsigned long u64;\n__attribute__((wvmcc_memspace(4))) typedef u64 W;", nullptr},
        {"scalar claim: attribute after the declarator",
         "typedef unsigned long u64;\ntypedef u64 W __attribute__((wvmcc_memspace(4)));", nullptr},
        {"scalar claim: index above 14",
         "typedef unsigned long u64;\ntypedef u64 __attribute__((wvmcc_memspace(15))) X;", "must be in 0..14"},
        {"scalar claim: no index",
         "typedef unsigned long u64;\ntypedef u64 __attribute__((wvmcc_memspace)) X;", "requires an integer"},
        {"scalar claim on an object declaration",
         "typedef unsigned long u64;\nu64 __attribute__((wvmcc_memspace(4))) x;", "typedef of a scalar type"},
        {"scalar claim on a function definition",
         "__attribute__((wvmcc_memspace(4))) int f(void) { return 0; }", "typedef of a scalar type"},
        {"scalar claim on a block-scope object",
         "long f(void) { long __attribute__((wvmcc_memspace(4))) x = 0; return x; }", "typedef of a scalar type"},
        {"scalar claim on an array typedef",
         "typedef unsigned long u64;\ntypedef u64 A[2] __attribute__((wvmcc_memspace(4)));",
         "typedef of a scalar type"},
        {"scalar claim on a function typedef",
         "typedef int F(void) __attribute__((wvmcc_memspace(4)));", "typedef of a scalar type"},
        {"scalar claim on a typedef of a struct",
         "struct S { int a; };\ntypedef struct S __attribute__((wvmcc_memspace(4))) T;",
         "typedef of a scalar type"},
        {"scalar claim on a typedef of void",
         "typedef void __attribute__((wvmcc_memspace(4))) V;", "typedef of a scalar type"},
        {"scalar claim on two typedef-names",
         "typedef unsigned long u64;\ntypedef u64 __attribute__((wvmcc_memspace(4))) A, B;",
         "must declare a single name"},
        {"re-typedef with the same memory", W + "typedef W __attribute__((wvmcc_memspace(4))) W4;", nullptr},
        {"re-typedef with another memory", W + "typedef W __attribute__((wvmcc_memspace(5))) W5;",
         "already claimed for memory 4"},
        {"block-scope claimed typedef",
         "typedef unsigned long u64;\n"
         "u64 f(u64 a) { typedef u64 __attribute__((wvmcc_memspace(4))) BW; return *(BW *)a; }", nullptr},
        {"automatic object of a claimed scalar type", W + "long f(void) { W x = 0; return (long)x; }",
         "would live in memory 1"},
        {"automatic object of a re-typedef'd claimed type", W + "typedef const W CW;\n"
         "long f(void) { CW x = 0; return (long)x; }", "would live in memory 1"},
        {"file-scope object of a claimed scalar type", W + "W g;", "would live in memory 0"},
        {"file-scope object placed in the claimed memory", W + "W g __attribute__((wvmcc_memidx(4)));", nullptr},
        {"file-scope array placed in the claimed memory", W + "W g[8] __attribute__((wvmcc_memidx(4)));", nullptr},
        {"claimed scalar parameter by value", W + "long f(W x) { return (long)x; }",
         "passed or returned by value"},
        {"claimed scalar return by value", W + "W f(void);", "passed or returned by value"},
        {"pointer to a claimed scalar parameter", W + "long f(W *p) { return (long)*p; }", nullptr},
        {"memory-0 scalar claim, file-scope object",
         "typedef unsigned long u64;\ntypedef u64 __attribute__((wvmcc_memspace(0))) Z;\nZ g;", nullptr},
        {"memory-0 scalar claim, automatic object",
         "typedef unsigned long u64;\ntypedef u64 __attribute__((wvmcc_memspace(0))) Z;\n"
         "long f(void) { Z x = 0; return (long)x; }", "would live in memory 1"},
        {"unclaimed struct embedding a claimed scalar, as a local",
         W + "struct O { W w; };\nlong f(void) { struct O o; return (long)o.w; }", "would live in memory 1"},
        {"struct claimed for another memory embedding a claimed scalar",
         W + "struct __attribute__((wvmcc_memspace(3))) O { W w; };", "embeds a member"},
        {"struct claimed for the same memory embedding a claimed scalar",
         W + "struct __attribute__((wvmcc_memspace(4))) O { W w; };", nullptr},
        {"unclaimed struct with a claimed scalar and a struct for another memory",
         W + "struct __attribute__((wvmcc_memspace(3))) B { int b; };\nstruct C { W w; struct B b; };",
         "different memories"},
        {"other attribute between specifiers and declarator at block scope",
         "long f(void) { typedef long __attribute__((aligned(8))) L; L x = 1; return x; }", nullptr},
        {"other attribute after the keyword",
         "struct __attribute__((packed)) P { int a; };\nint f(struct P *p) { return p->a; }", nullptr},
    };
    for (const auto& c : cases) {
        auto r = compile(c.src);
        if (c.error) expect(hasError(r.diags, c.error), std::string(c.what) + ": rejected (\"" + c.error + "\")");
        else expect(!hasError(r.diags), std::string(c.what) + ": accepted");
    }
    // #337: wvmcc_memidx(0) on a memory-0 object is #323's range error alone;
    // the claim check sees memory 0 and adds nothing. (This harness runs
    // codegen even after Semantic errors, so #324's "internal error" backstop
    // for the same index also appears; the driver stops before it.)
    {
        auto r = compile(Z0 + "__attribute__((wvmcc_memidx(0))) struct Z g;");
        int errs = 0;
        for (const auto& d : r.diags)
            if (d.severity == wvmcc::Diagnostic::Severity::Error
                && d.message.rfind("internal error:", 0) != 0) ++errs;
        expect(hasError(r.diags, "must be in 2..14") && errs == 1,
               "wvmcc_memidx(0) on a memory-0 object: one error, the memidx range");
    }

    if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
    std::cout << "memspace-claim: all checks passed\n";
    return 0;
}
