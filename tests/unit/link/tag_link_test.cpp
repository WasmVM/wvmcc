// #131: the linker's handling of tags — merging, index remapping, symbol
// resolution, dead-code elimination and the map output.
//
// wvmcc does not emit tags yet (that arrives with setjmp/longjmp, #133), so
// every input here is a hand-built WasmModule rather than something the
// compiler produced. Each case is written so it fails if the corresponding
// piece of tag handling is removed.
#include "link/Linker.hpp"
#include "link/LinkContext.hpp"
#include "link/ModuleMerge.hpp"
#include "link/SymbolResolver.hpp"
#include "link/MapWriter.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <variant>

using namespace wvmcc::link;
using namespace wvmcc::link::merge;

static int failures = 0;
#define EXPECT(cond, msg)                                                     \
    do {                                                                      \
        if (!(cond)) { std::fprintf(stderr, "FAIL: %s (%s:%d)\n", msg,        \
                                    __FILE__, __LINE__); ++failures; }        \
    } while (0)

namespace {

// Count the imports of one descriptor kind.
template <typename Desc>
int importsOfKind(const WasmVM::WasmModule& m) {
    int n = 0;
    for (const auto& imp : m.imports) {
        if (std::holds_alternative<Desc>(imp.desc)) ++n;
    }
    return n;
}

// The tag index a `throw` in function `funcIdx` names, or -1 if there is none.
long throwTagIn(const WasmVM::WasmModule& m, size_t funcIdx) {
    if (funcIdx >= m.funcs.size()) return -1;
    for (const auto& instr : m.funcs[funcIdx].body) {
        if (instr.opcode == WasmVM::Opcode::Throw) {
            if (auto* one = std::get_if<WasmVM::WasmInstr::OneIdx>(&instr.imm))
                return (long)one->index;
        }
    }
    return -1;
}

// The tag index the first `catch` clause of a `try_table` in `funcIdx` names.
long catchTagIn(const WasmVM::WasmModule& m, size_t funcIdx) {
    if (funcIdx >= m.funcs.size()) return -1;
    for (const auto& instr : m.funcs[funcIdx].body) {
        if (instr.opcode == WasmVM::Opcode::Try_table) {
            if (auto* tab = std::get_if<WasmVM::WasmInstr::TryTab>(&instr.imm)) {
                for (const auto& c : tab->catches) {
                    if (c.kind == WasmVM::Instr::TryCatchEntry::Catch)
                        return (long)c.tag_idx;
                }
            }
        }
    }
    return -1;
}

// The block type a `try_table` in `funcIdx` carries, or -1 if it has none.
long tryTableTypeIn(const WasmVM::WasmModule& m, size_t funcIdx) {
    if (funcIdx >= m.funcs.size()) return -1;
    for (const auto& instr : m.funcs[funcIdx].body) {
        if (instr.opcode == WasmVM::Opcode::Try_table) {
            if (auto* tab = std::get_if<WasmVM::WasmInstr::TryTab>(&instr.imm))
                return tab->type.has_value() ? (long)*tab->type : -1;
        }
    }
    return -1;
}

// A TU that defines a tag of type `(param i32)`, exports it under `tagName`,
// and has one function that throws it.
WasmVM::WasmModule makeTagDefiner(const std::string& tagName,
                                  const std::string& funcExport) {
    WasmVM::WasmModule m;

    WasmVM::FuncType tagTy;              // type 0: (i32) -> ()
    tagTy.params.push_back(WasmVM::ValueType::i32);
    m.types.push_back(WasmVM::SubType(tagTy));

    WasmVM::FuncType fnTy;               // type 1: () -> ()
    m.types.push_back(WasmVM::SubType(fnTy));

    m.tags.push_back(0);                 // tag 0 : type 0

    WasmVM::WasmFunc fn;
    fn.typeidx = 1;
    fn.body.push_back(WasmVM::Instr::I32_const{7});
    fn.body.push_back(WasmVM::Instr::Throw{0});
    fn.body.push_back(WasmVM::Instr::End{});
    m.funcs.push_back(fn);

    WasmVM::WasmExport tagEx;
    tagEx.name = tagName;
    tagEx.desc = WasmVM::WasmExport::DescType::tag;
    tagEx.index = 0;
    m.exports.push_back(tagEx);

    WasmVM::WasmExport fnEx;
    fnEx.name = funcExport;
    fnEx.desc = WasmVM::WasmExport::DescType::func;
    fnEx.index = 0;
    m.exports.push_back(fnEx);

    return m;
}

// A TU that imports a tag of the same shape and catches it in a try_table.
// The try_table carries a block type too, so the type remap is exercised.
WasmVM::WasmModule makeTagUser(const std::string& tagModule,
                               const std::string& tagName,
                               const std::string& funcExport) {
    WasmVM::WasmModule m;

    WasmVM::FuncType tagTy;              // type 0: (i32) -> ()
    tagTy.params.push_back(WasmVM::ValueType::i32);
    m.types.push_back(WasmVM::SubType(tagTy));

    WasmVM::FuncType blockTy;            // type 1: () -> i32, the block type
    blockTy.results.push_back(WasmVM::ValueType::i32);
    m.types.push_back(WasmVM::SubType(blockTy));

    WasmVM::FuncType fnTy;               // type 2: () -> ()
    m.types.push_back(WasmVM::SubType(fnTy));

    WasmVM::WasmImport imp;
    imp.module = tagModule;
    imp.name = tagName;
    imp.desc = WasmVM::TagType{0};
    m.imports.push_back(imp);

    WasmVM::Instr::Try_table tt;
    tt.type = 1;                         // block type = type 1
    WasmVM::Instr::TryCatchEntry katch;
    katch.kind = WasmVM::Instr::TryCatchEntry::Catch;
    katch.tag_idx = 0;                   // the imported tag
    katch.label_idx = 0;
    tt.catches.push_back(katch);

    WasmVM::WasmFunc fn;
    fn.typeidx = 2;
    fn.body.push_back(tt);
    fn.body.push_back(WasmVM::Instr::End{});
    m.funcs.push_back(fn);

    WasmVM::WasmExport fnEx;
    fnEx.name = funcExport;
    fnEx.desc = WasmVM::WasmExport::DescType::func;
    fnEx.index = 0;
    m.exports.push_back(fnEx);

    return m;
}

// ---------------------------------------------------------------------------

// A defined tag survives the merge, and the throw that names it still does.
void test_tag_definition_merges() {
    LinkContext ctx;
    auto def = makeTagDefiner("my_tag", "raise");
    mergeOne(ctx, def, "def.o");
    EXPECT(!ctx.hasErrors(), "merging a TU that defines a tag: no errors");
    EXPECT(ctx.output.tags.size() == 1, "the defined tag reaches the output");
    EXPECT(throwTagIn(ctx.output, 0) == 0, "throw still names tag 0");

    bool tagExported = false;
    for (const auto& ex : ctx.output.exports) {
        if (ex.desc == WasmVM::WasmExport::DescType::tag && ex.name == "my_tag") {
            tagExported = true;
            EXPECT(ex.index == 0, "the tag export names tag 0");
        }
    }
    EXPECT(tagExported, "the tag export survives the merge");
}

// A tag import survives the merge and keeps its own index space, and the
// try_table's block type is remapped along with its catch clause.
void test_tag_import_and_try_table_remap() {
    LinkContext ctx;
    auto user = makeTagUser("libc", "my_tag", "use");
    mergeOne(ctx, user, "user.o");
    EXPECT(!ctx.hasErrors(), "merging a TU that imports a tag: no errors");
    EXPECT(importsOfKind<WasmVM::TagType>(ctx.output) == 1,
           "the tag import reaches the output (not dropped)");
    EXPECT(catchTagIn(ctx.output, 0) == 0, "the catch names the imported tag 0");

    // The block type must have been translated into the output's type section.
    // The input's type 1 is `() -> i32`; find where that landed.
    long want = -1;
    for (size_t i = 0; i < ctx.output.types.size(); ++i) {
        const auto& ft = ctx.output.types[i].func();
        if (ft.params.empty() && ft.results.size() == 1 &&
            ft.results[0] == WasmVM::ValueType::i32) {
            want = (long)i;
        }
    }
    EXPECT(want >= 0, "the try_table's block type is present in the output");
    EXPECT(tryTableTypeIn(ctx.output, 0) == want,
           "the try_table's block type index was remapped");
}

// The definer and the user link together: the import resolves to the
// definition and both sides end up naming one tag.
void test_cross_tu_resolution() {
    LinkContext ctx;
    auto def = makeTagDefiner("my_tag", "raise");
    auto user = makeTagUser("libc", "my_tag", "use");
    mergeOne(ctx, def, "def.o");
    mergeOne(ctx, user, "user.o");
    EXPECT(!ctx.hasErrors(), "merging both TUs: no errors");

    // Before resolution the two name different tags: the definition sits after
    // the import in the index space.
    EXPECT(importsOfKind<WasmVM::TagType>(ctx.output) == 1,
           "one tag import before resolution");

    resolve::resolveImports(ctx);
    EXPECT(!ctx.hasErrors(), "resolving imports: no errors");
    EXPECT(importsOfKind<WasmVM::TagType>(ctx.output) == 0,
           "the tag import is resolved away");
    EXPECT(ctx.output.tags.size() == 1, "one defined tag remains");

    const long thrown = throwTagIn(ctx.output, 0);
    const long caught = catchTagIn(ctx.output, 1);
    EXPECT(thrown >= 0 && caught >= 0, "both the throw and the catch survive");
    EXPECT(thrown == caught,
           "the throw and the catch name the SAME tag after resolution");

    // And that tag is the defined one, now at index 0 with no imports left.
    EXPECT(thrown == 0, "the surviving tag is the definition, at index 0");
}

// A tag import from a host module is left unresolved rather than bound to an
// unrelated export of the same name — the control for the case above.
void test_host_tag_import_not_resolved() {
    LinkContext ctx;
    ctx.opts.import_modules.push_back("hostmod");
    auto def = makeTagDefiner("my_tag", "raise");
    auto user = makeTagUser("hostmod", "my_tag", "use");
    mergeOne(ctx, def, "def.o");
    mergeOne(ctx, user, "user.o");
    resolve::resolveImports(ctx);
    EXPECT(importsOfKind<WasmVM::TagType>(ctx.output) == 1,
           "a host-module tag import stays unresolved");
}

// A new tag import in a later TU shifts the tags already defined, and the
// references to them shift with it.
void test_shift_on_later_tag_import() {
    LinkContext ctx;
    auto def = makeTagDefiner("my_tag", "raise");
    mergeOne(ctx, def, "def.o");
    EXPECT(throwTagIn(ctx.output, 0) == 0, "before: the throw names tag 0");

    // A second TU importing a *different* tag adds an import ahead of every
    // definition, so the defined tag moves from 0 to 1.
    auto user = makeTagUser("libc", "other_tag", "use");
    mergeOne(ctx, user, "user.o");
    EXPECT(!ctx.hasErrors(), "merging the importing TU: no errors");
    EXPECT(throwTagIn(ctx.output, 0) == 1,
           "the first TU's throw follows its tag to index 1");
    EXPECT(catchTagIn(ctx.output, 1) == 0,
           "the new import takes index 0 and its catch names it");
}

// remapInstr's tag handling, with indices that actually move.
//
// The cases above merge a single TU, or merge into an empty output, so a tag's
// input index equals its output index and remapping is indistinguishable from
// doing nothing. (Mutation-testing this file caught exactly that: deleting the
// throw / try_table remapping left every other case green.) Here a prior TU
// occupies the low indices first, so every index the second TU carries has to
// move, and a missing remap gives a visibly wrong answer.
void test_remap_with_moved_indices() {
    LinkContext ctx;

    // TU A: defines tag "a" and throws it. Contributes (i32)->() as type 0 and
    // ()->() as type 1, so B's types cannot land where they started either.
    auto a = makeTagDefiner("a", "raiseA");
    mergeOne(ctx, a, "a.o");
    EXPECT(!ctx.hasErrors(), "merging TU A: no errors");

    // TU B: imports tag "x" (which takes tag-import slot 0 and pushes A's
    // definition up), defines tag "b", and has one function that both throws
    // and catches "b" inside a try_table with an ()->i32 block type.
    WasmVM::WasmModule b;
    WasmVM::FuncType tagTy;                 // type 0: (i32) -> ()
    tagTy.params.push_back(WasmVM::ValueType::i32);
    b.types.push_back(WasmVM::SubType(tagTy));
    WasmVM::FuncType blockTy;               // type 1: () -> i32
    blockTy.results.push_back(WasmVM::ValueType::i32);
    b.types.push_back(WasmVM::SubType(blockTy));
    WasmVM::FuncType fnTy;                  // type 2: () -> ()
    b.types.push_back(WasmVM::SubType(fnTy));

    WasmVM::WasmImport imp;                 // tag import → input tag 0
    imp.module = "libc";
    imp.name = "x";
    imp.desc = WasmVM::TagType{0};
    b.imports.push_back(imp);

    b.tags.push_back(0);                    // defined tag → input tag 1

    WasmVM::Instr::Try_table tt;
    tt.type = 1;                            // block type → input type 1
    WasmVM::Instr::TryCatchEntry katch;
    katch.kind = WasmVM::Instr::TryCatchEntry::Catch;
    katch.tag_idx = 1;                      // catches the DEFINED tag
    katch.label_idx = 0;
    tt.catches.push_back(katch);

    WasmVM::WasmFunc fn;
    fn.typeidx = 2;
    fn.body.push_back(tt);
    fn.body.push_back(WasmVM::Instr::I32_const{1});
    fn.body.push_back(WasmVM::Instr::Throw{1});   // throws the DEFINED tag
    fn.body.push_back(WasmVM::Instr::End{});
    b.funcs.push_back(fn);

    WasmVM::WasmExport fnEx;
    fnEx.name = "useB";
    fnEx.desc = WasmVM::WasmExport::DescType::func;
    fnEx.index = 0;
    b.exports.push_back(fnEx);

    mergeOne(ctx, b, "b.o");
    EXPECT(!ctx.hasErrors(), "merging TU B: no errors");

    // Tag index space now: import "x" at 0, then A's "a", then B's "b".
    EXPECT(importsOfKind<WasmVM::TagType>(ctx.output) == 1, "one tag import");
    EXPECT(ctx.output.tags.size() == 2, "two defined tags");
    EXPECT(throwTagIn(ctx.output, 0) == 1,
           "TU A's throw moved from tag 0 to tag 1");
    EXPECT(throwTagIn(ctx.output, 1) == 2,
           "TU B's throw was remapped from input tag 1 to output tag 2");
    EXPECT(catchTagIn(ctx.output, 1) == 2,
           "TU B's catch was remapped from input tag 1 to output tag 2");

    // The block type moved too: ()->i32 was input type 1, and lands after the
    // two types TU A already interned.
    long want = -1;
    for (size_t i = 0; i < ctx.output.types.size(); ++i) {
        const auto& ft = ctx.output.types[i].func();
        if (ft.params.empty() && ft.results.size() == 1 &&
            ft.results[0] == WasmVM::ValueType::i32) {
            want = (long)i;
        }
    }
    EXPECT(want > 1, "()->i32 landed past TU A's types (so the index moved)");
    EXPECT(tryTableTypeIn(ctx.output, 1) == want,
           "the try_table's block type was remapped to its new index");
}

// The map names the tag kind and reports the tag section.
void test_map_output() {
    LinkContext ctx;
    auto def = makeTagDefiner("my_tag", "raise");
    auto user = makeTagUser("libc", "other_tag", "use");
    mergeOne(ctx, def, "def.o");
    mergeOne(ctx, user, "user.o");

    const std::string path = "tag_link_test.map";
    ctx.opts.map_path = path;
    map::writeMap(ctx);

    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    std::remove(path.c_str());

    EXPECT(text.find("Tags:") != std::string::npos,
           "the map has a Tags section");
    EXPECT(text.find("libc.other_tag [tag]") != std::string::npos ||
           text.find("[tag]") != std::string::npos,
           "the map names the tag import kind (not '?')");
    EXPECT(text.find("my_tag") != std::string::npos,
           "the map lists the exported tag by name");
}

} // namespace

int main() {
    test_tag_definition_merges();
    test_tag_import_and_try_table_remap();
    test_cross_tu_resolution();
    test_host_tag_import_not_resolved();
    test_shift_on_later_tag_import();
    test_remap_with_moved_indices();
    test_map_output();

    if (failures == 0) {
        std::cout << "tag link tests passed" << std::endl;
        return 0;
    }
    std::cerr << failures << " tag link test(s) failed" << std::endl;
    return 1;
}
