#include "RelocSection.hpp"

#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

namespace wvmcc::codegen {

namespace {

// LEB128 helpers — sufficient for the small payloads in linking / reloc.CODE.
void writeU(std::vector<uint8_t>& out, uint64_t v) {
    do {
        uint8_t b = (uint8_t)(v & 0x7f);
        v >>= 7;
        if (v) b |= 0x80;
        out.push_back(b);
    } while (v);
}

void writeS(std::vector<uint8_t>& out, int64_t v) {
    bool more = true;
    while (more) {
        uint8_t b = (uint8_t)(v & 0x7f);
        v >>= 7; // arithmetic shift (sign-extends in C++20 for signed types)
        bool signBit = (b & 0x40) != 0;
        if ((v == 0 && !signBit) || (v == -1 && signBit)) {
            more = false;
        } else {
            b |= 0x80;
        }
        out.push_back(b);
    }
}

void writeBytes(std::vector<uint8_t>& out, const std::string& s) {
    writeU(out, s.size());
    out.insert(out.end(), s.begin(), s.end());
}

// Emit a custom section to `os`.
void emitCustomSection(std::ostream& os, const std::string& name,
                       const std::vector<uint8_t>& body) {
    // section_id = 0 (custom)
    char id = 0;
    os.write(&id, 1);
    // payload = name (LEB-prefixed) + body
    std::vector<uint8_t> payload;
    writeBytes(payload, name);
    payload.insert(payload.end(), body.begin(), body.end());
    // size: LEB
    std::vector<uint8_t> sizeBytes;
    writeU(sizeBytes, payload.size());
    os.write(reinterpret_cast<const char*>(sizeBytes.data()),
             (std::streamsize)sizeBytes.size());
    os.write(reinterpret_cast<const char*>(payload.data()),
             (std::streamsize)payload.size());
}

} // namespace

// LANG-6.6-06 / #164: address-constant pointers baked into data segments
// (ModuleCodegen::getDataSegDataRelocs / getDataSegFuncPtrRelocs) travel in
// reloc.DATAPTR / reloc.DATAFP, so an object linked from disk or an archive is
// rebased like a TU compiled in the same invocation. Both sections share
// reloc.FUNCPTR's layout: section_index (0), count, then (data segment index,
// byte offset within that segment) pairs.
static void emitDataSegRelocSection(std::ostream& os, const std::string& name,
                                    const std::vector<ModuleCodegen::DataSegReloc>& sites) {
    if (sites.empty()) return;
    std::vector<uint8_t> body;
    writeU(body, 0);                      // section_index = 0
    writeU(body, sites.size());
    for (const auto& s : sites) {
        writeU(body, s.dataIndex);
        writeU(body, s.byteOffset);
    }
    emitCustomSection(os, name, body);
}

// #220: reloc.DATASYM — data-segment sites that hold the address of an
// object another input defines (docs/object-format.md): version, count, then
// (data segment index, byte offset within that segment, symbol name). Not
// written when there are no such sites.
static void emitDataSymRelocSection(std::ostream& os,
                                    const std::vector<ModuleCodegen::DataSegSymReloc>& sites) {
    if (sites.empty()) return;
    std::vector<uint8_t> body;
    writeU(body, 1);                      // version
    writeU(body, sites.size());
    for (const auto& s : sites) {
        writeU(body, s.dataIndex);
        writeU(body, s.byteOffset);
        writeBytes(body, s.name);
    }
    emitCustomSection(os, "reloc.DATASYM", body);
}

void appendRelocSections(std::ostream& os, const ModuleCodegen& cg) {
    const auto& syms  = cg.getDataSymbols();
    const auto& relocs = cg.getRelocations();

    // Data-segment sites go out whether or not the code has any relocations.
    emitDataSegRelocSection(os, "reloc.DATAPTR", cg.getDataSegDataRelocs());
    emitDataSegRelocSection(os, "reloc.DATAFP", cg.getDataSegFuncPtrRelocs());
    emitDataSymRelocSection(os, cg.getDataSegSymRelocs());

    // Skip entirely when there's nothing to record — keeps default-mode
    // hello-world modules from accumulating empty sections.
    if (syms.empty() && relocs.empty() && cg.getFuncPtrRelocs().empty()) return;

    // --- linking section ---
    {
        std::vector<uint8_t> body;
        writeU(body, 2);                  // version (LLVM convention)
        writeU(body, syms.size());
        for (const auto& s : syms) {
            writeU(body, s.address);
            writeBytes(body, s.name);
        }
        emitCustomSection(os, "linking", body);
    }

    // --- reloc.CODE section ---
    {
        std::vector<uint8_t> body;
        writeU(body, 0);                  // section_index = 0
        writeU(body, relocs.size());
        for (const auto& r : relocs) {
            writeU(body, r.codeFuncIdx);
            writeU(body, r.instrIdx);
            writeU(body, r.dataSymbolIdx);
            writeS(body, r.addend);
        }
        emitCustomSection(os, "reloc.CODE", body);
    }

    // --- reloc.FUNCPTR section (#79) ---
    // Function-pointer i64.const sites whose embedded funcref-table slot the
    // linker rebases when merging per-TU tables. Just (funcIdx, instrIdx) pairs.
    {
        const auto& fpRelocs = cg.getFuncPtrRelocs();
        if (!fpRelocs.empty()) {
            std::vector<uint8_t> body;
            writeU(body, 0);              // section_index = 0
            writeU(body, fpRelocs.size());
            for (const auto& r : fpRelocs) {
                writeU(body, r.codeFuncIdx);
                writeU(body, r.instrIdx);
            }
            emitCustomSection(os, "reloc.FUNCPTR", body);
        }
    }
}

void appendLinkOnlyExportsSection(std::ostream& os, const ModuleCodegen& cg) {
    const auto& names = cg.getLinkOnlyExports();
    if (names.empty()) return;
    std::vector<uint8_t> body;
    writeU(body, names.size());
    for (const auto& n : names) writeBytes(body, n);
    emitCustomSection(os, "wvmcc.link-only-exports", body);
}

void appendDataAlignSection(std::ostream& os, const ModuleCodegen& cg) {
    const size_t align = cg.getDataMaxAlign();
    if (align <= 8) return;
    std::vector<uint8_t> body;
    writeU(body, align);
    emitCustomSection(os, "wvmcc.data-align", body);
}

void appendFramesSection(std::ostream& os, const ModuleCodegen& cg) {
    const auto& frames = cg.getFrames();
    if (frames.empty()) return;
    size_t count = 0;
    for (const auto& [func, funcFrames] : frames) count += funcFrames.size();
    std::vector<uint8_t> body;
    writeU(body, 1);                  // version
    writeU(body, count);
    // wvmcc#344: one entry per frame; a function with several repeats its index.
    for (const auto& [func, funcFrames] : frames) {
        for (const auto& frame : funcFrames) {
            writeU(body, func);
            writeU(body, frame.framePointerLocal);
            writeU(body, frame.frameSize);
            writeU(body, frame.objects.size());
            for (const auto& [offset, size] : frame.objects) {
                writeU(body, offset);
                writeU(body, size);
            }
        }
    }
    emitCustomSection(os, "wvmcc.frames", body);
}

void appendSignaturesSection(std::ostream& os,
                             const std::vector<wvmcc::link::SignatureRecord>& records) {
    if (records.empty()) return;
    std::vector<uint8_t> body;
    writeU(body, 1);   // version
    writeU(body, records.size());
    for (const auto& record : records) {
        body.push_back((uint8_t)record.kind);
        writeBytes(body, record.name);
        writeBytes(body, record.signature);
    }
    emitCustomSection(os, "wvmcc.signatures", body);
}

} // namespace wvmcc::codegen
