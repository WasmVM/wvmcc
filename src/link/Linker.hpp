#pragma once

#include <cstdint>
#include <WasmVM.hpp>
#include <WasmVM/opt.hpp>
#include "SignatureRecord.hpp"
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>
#include <variant>

namespace wvmcc::link {

// A code site holding an absolute data-segment pointer (an `i64.const` whose
// value is a mem[0] data address). M2-L8 uses these to rewrite the constants
// when a TU's data is rebased to a non-overlapping region during merge.
// Indices are *input-module-local*: `funcIdx` indexes the module's defined
// functions (imports excluded); `instrIdx` is the position within that
// function's body.
struct DataPtrSite {
    uint32_t funcIdx;
    uint32_t instrIdx;
};

// LANG-6.6-06: an absolute pointer baked into a *data segment*'s bytes (an
// address-constant initializer, e.g. `static int *p = &obj;`). Unlike
// DataPtrSite (a code-located i64.const), this is a little-endian i64 inside a
// `module.datas` payload: `dataIdx` indexes the input's data segments,
// `byteOffset` is the i64's offset within that segment's `init`. Data-address
// sites are rebased by the TU's data delta; funcptr-slot sites by its
// table-slot delta.
struct DataSegPtrSite {
    uint32_t dataIdx;
    uint32_t byteOffset;
};

// #220: a data-segment site holding the address of the object `name`, which
// another input defines (reloc.DATASYM, docs/object-format.md). The segment's
// little-endian i64 at `byteOffset` holds the addend; the linker adds the
// object's final address.
struct DataSegSymSite {
    uint32_t dataIdx;
    uint32_t byteOffset;
    std::string name;
};

// wvmcc#344: one function's shadow-stack frame as an object's `wvmcc.frames`
// section (docs/object-format.md) or a TU compiled from source gives it:
// `func` is the defined-function index in that input (imports not counted),
// `framePointer` the frame-pointer local, objects (offset, size) from it.
struct FrameRecord {
    uint32_t func = 0;
    uint32_t framePointer = 0;
    uint64_t frameSize = 0;
    std::vector<std::pair<uint64_t, uint64_t>> objects;
};

// The two kinds of LinkInput (below), defined at namespace scope so they are
// complete before LinkInput is. While InMemoryModule was nested in LinkInput,
// GCC 13 rejected every `LinkInput in;` ("use of deleted function", through
// the default constructor of its std::variant member) once the struct gained
// a default member initializer (dataAlign); Apple clang and GCC 15 accepted it
// (#186).
struct LinkInMemoryModule {
    WasmVM::WasmModule module;
    std::string origin; // path or "<in-memory>" for diagnostics
    std::vector<DataPtrSite> dataRelocs; // M2-L8 data-pointer sites
    // #79: function-pointer sites — `i64.const (tag | slot)` constants whose
    // embedded funcref-table slot is rebased when per-TU tables are merged.
    std::vector<DataPtrSite> funcPtrRelocs;
    // LANG-6.6-06: address-constant pointers baked into data segments.
    // `dataSegDataRelocs` shift by the data delta; `dataSegFuncPtrRelocs`
    // (funcptr-slot bytes) shift by the table-slot delta.
    std::vector<DataSegPtrSite> dataSegDataRelocs;
    std::vector<DataSegPtrSite> dataSegFuncPtrRelocs;
    // #152: exports that exist only for symbol resolution; the linker
    // drops them from the final module.
    std::vector<std::string> linkOnlyExports;
    // #169: largest alignment of any object in this TU's static data, from
    // its `wvmcc.data-align` section; 8 when the section is absent.
    uint64_t dataAlign = 8;
    // #220: addresses of objects other inputs define (reloc.DATASYM).
    std::vector<DataSegSymSite> dataSegSymRelocs;
    // wvmcc#344: the input's shadow-stack frames (wvmcc.frames); empty when
    // the object has no such section.
    std::vector<FrameRecord> frames;
    // The input's described functions (wvmcc.signatures);
    // empty when it has none. Carried to the linked module unchanged.
    std::vector<SignatureRecord> signatures;
};
struct LinkArchivePath {
    std::string path; // resolved filesystem path
};

// One input to the linker. Either an in-memory module (a freshly compiled
// user TU) or an on-disk path to a wasmvm-ar archive ("libX.a").
struct LinkInput {
    using InMemoryModule = LinkInMemoryModule;
    using ArchivePath = LinkArchivePath;
    std::variant<InMemoryModule, ArchivePath> source;
};

struct LinkOptions {
    bool verbose       = false;   // -v: log phase boundaries
    bool no_stdlib     = false;   // -nostdlib: skip default libc linking
    // optimizations#5, #10: the level the wasm optimizer runs at on the linked
    // module. O0 (from -O0, or a build with WVMCC_DEFAULT_OPT_LEVEL=O0) runs
    // nothing: the linker removes no dead function or tag either.
    WasmVM::Opt::Level opt_level = WasmVM::Opt::Level::O2;
    std::string map_path;         // M2-L10: --map=<path> to emit a map
    // Sysroot is resolved by the driver (M2-J) and passed in for archive
    // lookups. Unused in M2-L1 but stored for forward compatibility.
    std::string sysroot;
    // --import-module: extra host-import modules this link accepts as
    // satisfied-at-instantiation, on top of the built-in sys_proc/sys_fs.
    // An embedder other than wasmvm's own sysenv -- one that ships its own
    // host modules -- names them here so a multi-TU program that imports from
    // them links instead of failing on an undefined reference.
    std::vector<std::string> import_modules;
    // #162: --max-memory=N:PAGES — the declared maximum of memory N in the
    // final module, in 64 KiB pages. crt0 defines the memories, so it applies
    // these; a memory without an entry has no maximum.
    std::map<uint32_t, uint64_t> max_memory_pages;
};

struct LinkResult {
    WasmVM::WasmModule module;
    bool ok = true;
    // Verbose log lines (always populated; printed by the driver when -v).
    std::vector<std::string> log;
    // Every in-memory input's described functions, in input
    // order, for the linked module's wvmcc.signatures section. Archive members
    // contribute none.
    std::vector<SignatureRecord> signatures;
};

// Run the integrated linker pipeline on `inputs` in command-line order.
// Returns the final WasmModule and a status. Diagnostics go to stderr via
// the driver (the linker collects them on LinkContext for the driver to
// flush — see LinkContext.hpp).
LinkResult link(std::vector<LinkInput> inputs, const LinkOptions& opts);

} // namespace wvmcc::link
