#include "ObjectOptimizer.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <WasmVM/opt.hpp>

namespace wvmcc::codegen {

namespace {

// A site's kind is the relocation section it came from in the top byte, and
// for the two that carry more than a position, what that is in the rest: the
// data symbol of a reloc.CODE entry, the name of a reloc.DATASYM entry. The
// optimizer compares kinds when it decides whether two functions or segments
// are the same, so two sites have the same kind exactly when the linker would
// patch them the same way.
constexpr std::uint32_t kClassShift = 24;
constexpr std::uint32_t kPayloadMask = (1u << kClassShift) - 1;
enum Class : std::uint32_t {
    kCode = 1,         // reloc.CODE; payload: data symbol index
    kFuncPtr = 2,      // reloc.FUNCPTR
    kDataPtr = 3,      // reloc.DATAPTR
    kDataFuncPtr = 4,  // reloc.DATAFP
    kDataSym = 5,      // reloc.DATASYM; payload: index into the name table
};

std::uint32_t kindOf(Class c, std::size_t payload) {
    return (static_cast<std::uint32_t>(c) << kClassShift) | static_cast<std::uint32_t>(payload);
}

Class classOf(std::uint32_t kind) { return static_cast<Class>(kind >> kClassShift); }

std::size_t payloadOf(std::uint32_t kind) { return kind & kPayloadMask; }

std::string describe(const char* section, std::size_t index, std::size_t at) {
    return std::string(section) + " entry at " + std::to_string(index) + "/" + std::to_string(at);
}

} // namespace

std::optional<std::string> checkRelocationSites(const WasmVM::WasmModule& module,
                                                const ModuleCodegen& cg) {
    auto codeSite = [&](const char* section, std::size_t func,
                        std::size_t instr) -> std::optional<std::string> {
        if (func >= module.funcs.size() || instr >= module.funcs[func].body.size()) {
            return describe(section, func, instr) + " is outside the module (func, instruction)";
        }
        if (module.funcs[func].body[instr].opcode != WasmVM::Opcode::I64_const) {
            return describe(section, func, instr) + " is not on an i64.const (func, instruction)";
        }
        return std::nullopt;
    };
    auto dataSite = [&](const char* section, std::size_t data,
                        std::size_t offset) -> std::optional<std::string> {
        if (data >= module.datas.size() || offset > module.datas[data].init.size() ||
            module.datas[data].init.size() - offset < 8) {
            return describe(section, data, offset) +
                   " does not have 8 bytes in its segment (segment, offset)";
        }
        return std::nullopt;
    };
    for (const auto& r : cg.getRelocations())
        if (auto e = codeSite("reloc.CODE", r.codeFuncIdx, r.instrIdx)) return e;
    for (const auto& r : cg.getFuncPtrRelocs())
        if (auto e = codeSite("reloc.FUNCPTR", r.codeFuncIdx, r.instrIdx)) return e;
    for (const auto& r : cg.getDataSegDataRelocs())
        if (auto e = dataSite("reloc.DATAPTR", r.dataIndex, r.byteOffset)) return e;
    for (const auto& r : cg.getDataSegFuncPtrRelocs())
        if (auto e = dataSite("reloc.DATAFP", r.dataIndex, r.byteOffset)) return e;
    for (const auto& r : cg.getDataSegSymRelocs())
        if (auto e = dataSite("reloc.DATASYM", r.dataIndex, r.byteOffset)) return e;
    return std::nullopt;
}

std::optional<std::string> declareShadowStack(const WasmVM::WasmModule& module,
                                              const ModuleCodegen& cg,
                                              WasmVM::Opt::Options& options) {
    if (cg.getStackPointerGlobal() < 0) return std::string("no __stack_pointer global to declare");
    WasmVM::Opt::MemoryDeclaration decl;
    decl.level = WasmVM::Opt::MemoryLevel::shadow_stack;
    decl.stack_pointer = static_cast<WasmVM::index_t>(cg.getStackPointerGlobal());
    // wvmcc#340: mem[1] never exceeds 2^60 bytes. Only __wvmcc_stack_grow grows
    // it (__builtin_wvmcc_memory_grow refuses memory 1), and it traps rather
    // than take the stack past 2^60 (#298), the first offset a tagged pointer
    // cannot name. So a frame address's tag bits are known to the optimizer.
    decl.address_bound = std::uint64_t(1) << 60;
    for (const auto& [func, funcFrames] : cg.getFrames()) {
      for (const auto& frame : funcFrames) {
        const std::string which = "the shadow-stack frame of defined function " + std::to_string(func);
        if (func >= module.funcs.size()) return which + " names no function";
        const WasmVM::WasmFunc& f = module.funcs[func];
        const auto& params = module.types.at(f.typeidx).func().params;
        const size_t fp = frame.framePointerLocal;
        if (fp < params.size() || fp >= params.size() + f.locals.size() ||
            f.locals[fp - params.size()].kind != WasmVM::ValueType::i64) {
            return which + " names a frame pointer that is not an i64 local of it";
        }
        WasmVM::Opt::FunctionFrame out;
        out.frame_pointer = static_cast<WasmVM::index_t>(fp);
        out.size = frame.frameSize;
        for (const auto& [offset, size] : frame.objects) {
            // A zero-size object has no bytes to keep; an address of it is
            // the next object's start, which the optimizer treats as that
            // object's.
            if (size == 0) continue;
            if (offset + size > frame.frameSize) return which + " has an object outside its frame";
            out.objects.push_back({offset, size});
        }
        decl.frames[static_cast<WasmVM::index_t>(func)].push_back(std::move(out));
      }
    }
    options.optimizable_memories[1] = std::move(decl);
    return std::nullopt;
}

std::optional<std::string> optimizeObject(WasmVM::WasmModule& module, ModuleCodegen& cg,
                                          WasmVM::Opt::Level level) {
    WasmVM::Opt::Sites sites;
    for (const auto& r : cg.getRelocations()) {
        if (r.dataSymbolIdx > kPayloadMask) return std::string("too many data symbols for the optimizer");
        sites.code.push_back({static_cast<WasmVM::index_t>(r.codeFuncIdx), r.instrIdx,
                              kindOf(kCode, r.dataSymbolIdx)});
    }
    for (const auto& r : cg.getFuncPtrRelocs()) {
        sites.code.push_back({static_cast<WasmVM::index_t>(r.codeFuncIdx), r.instrIdx,
                              kindOf(kFuncPtr, 0)});
    }
    for (const auto& r : cg.getDataSegDataRelocs()) {
        sites.data.push_back({static_cast<WasmVM::index_t>(r.dataIndex), r.byteOffset,
                              kindOf(kDataPtr, 0)});
    }
    for (const auto& r : cg.getDataSegFuncPtrRelocs()) {
        sites.data.push_back({static_cast<WasmVM::index_t>(r.dataIndex), r.byteOffset,
                              kindOf(kDataFuncPtr, 0)});
    }
    std::vector<std::string> names;
    std::unordered_map<std::string, std::size_t> nameIndex;
    for (const auto& r : cg.getDataSegSymRelocs()) {
        auto [it, inserted] = nameIndex.emplace(r.name, names.size());
        if (inserted) names.push_back(r.name);
        if (it->second > kPayloadMask) return std::string("too many reloc.DATASYM names for the optimizer");
        sites.data.push_back({static_cast<WasmVM::index_t>(r.dataIndex), r.byteOffset,
                              kindOf(kDataSym, it->second)});
    }

    WasmVM::Opt::Options options;
    options.level = level;
    options.exports_are_roots = true;
    options.remove_dead_functions = true;
    if (auto error = declareShadowStack(module, cg, options)) return error;   // #13
    const WasmVM::Opt::Result result = WasmVM::Opt::optimize(module, sites, options);
    if (!result.ok) {
        if (result.failed_pass.empty()) {
            return "the object does not validate before optimization: " + result.message;
        }
        return "optimizer pass '" + result.failed_pass +
               "' produced an invalid module and was rolled back: " + result.message;
    }

    std::vector<ModuleCodegen::Relocation> code;
    std::vector<ModuleCodegen::FuncPtrReloc> funcPtrs;
    std::vector<ModuleCodegen::DataSegReloc> dataSegData;
    std::vector<ModuleCodegen::DataSegReloc> dataSegFuncPtrs;
    std::vector<ModuleCodegen::DataSegSymReloc> dataSegSyms;
    for (const auto& site : sites.code) {
        switch (classOf(site.kind)) {
            case kCode:
                code.push_back({site.func, site.instr, payloadOf(site.kind), 0});
                break;
            case kFuncPtr:
                funcPtrs.push_back({site.func, site.instr});
                break;
            default:
                return std::string("the optimizer returned a code site of an unknown kind");
        }
    }
    for (const auto& site : sites.data) {
        switch (classOf(site.kind)) {
            case kDataPtr:
                dataSegData.push_back({site.data, site.offset});
                break;
            case kDataFuncPtr:
                dataSegFuncPtrs.push_back({site.data, site.offset});
                break;
            case kDataSym:
                dataSegSyms.push_back({site.data, site.offset, names.at(payloadOf(site.kind))});
                break;
            default:
                return std::string("the optimizer returned a data site of an unknown kind");
        }
    }
    cg.replaceRelocations(std::move(code), std::move(funcPtrs), std::move(dataSegData),
                          std::move(dataSegFuncPtrs), std::move(dataSegSyms));
    cg.remapCodeFuncInfo(result.function_map);

    // wvmcc#344: the frames as they stand after optimization, renumbered with
    // the functions and frame-pointer locals the passes moved; the object
    // carries them (wvmcc.frames) for the optimizer run on the linked module.
    // A frame the optimizer no longer lists (its function or frame pointer
    // removed) is dropped; one it copied into another function (inline) is
    // added. The optimizer carries each frame's size along.
    {
        std::map<size_t, std::vector<ModuleCodegen::FrameInfo>> frames;
        auto mem = result.memories.find(1);
        if (mem != result.memories.end()) {
            for (const auto& [func, funcFrames] : mem->second.frames) {
                for (const auto& frame : funcFrames) {
                    ModuleCodegen::FrameInfo out;
                    out.framePointerLocal = frame.frame_pointer;
                    out.frameSize = frame.size;
                    for (const auto& o : frame.objects) out.objects.push_back({o.offset, o.size});
                    frames[func].push_back(std::move(out));
                }
            }
        }
        cg.replaceFrames(std::move(frames));
    }

    if (auto error = checkRelocationSites(module, cg)) {
        return "a relocation does not survive optimization: " + *error;
    }
    return std::nullopt;
}

} // namespace wvmcc::codegen
