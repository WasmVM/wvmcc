#pragma once

#include <string>
#include <unordered_map>
#include <vector>
#include <memory>
#include <variant>
#include "../parser/AST.hpp"
#include <WasmVM.hpp>

namespace wvmcc::codegen {

// Variable information structures (must be defined before SymbolTable)
struct ScalarLocal {
    wvmcc::parser::TypeNodePtr type;
    bool isAddressTaken;
    int localIndex; // Index in Wasm function locals
};

struct MemoryLocal {
    wvmcc::parser::TypeNodePtr type;
    size_t frameOffset; // Offset from frame pointer
    // #294: a variable length array is not in the frame. This i64 local holds
    // its untagged mem[1] address; frameOffset is unused. Its element counts
    // are FunctionCodegen::vlaCounts_ (#295).
    int vlaBaseLocal = -1;
};

struct GlobalScalar {
    wvmcc::parser::TypeNodePtr type;
    bool isMutable;
    int globalIndex; // Index in Wasm module globals
};

struct GlobalMem {
    wvmcc::parser::TypeNodePtr type;
    int dataSegmentIndex; // Index in Wasm module data segments
    size_t address; // Memory address (meaningless when isImport — resolved at link)
    // Cross-TU `extern` data global (e.g. `extern int errno;`): no local
    // storage in this TU. Its address is carried by an imported Wasm global
    // (`importGlobalIndex`); references emit `global.get importGlobalIndex`
    // instead of a baked `i64.const address`. The linker resolves the import
    // to the defining TU's exported address-global (by `name`).
    bool isImport = false;
    std::string name;
    int importGlobalIndex = -1; // Wasm global index of the imported address (isImport)
    // Target linear memory for this object. 0 = default heap/static memory,
    // 1 = shadow stack (unused for file-scope objects), 2..14 = an explicit
    // placement requested via __attribute__((wvmcc_memidx(N))). A pointer to
    // this object carries `memidx` in its high nibble (see FunctionCodegen's
    // tagged-pointer model); a named access loads/stores `(memory memidx)`.
    uint8_t memidx = 0;
};

struct FuncSymbol {
    wvmcc::parser::TypeNodePtr type;
    int funcIndex; // Index in Wasm module functions
    bool isImport; // Whether this is an imported function
    bool isVariadic{false};       // trailing `...` in C signature
    bool noReturn{false};         // `_Noreturn` / __attribute__((noreturn))
    int namedParamCount{0};       // number of named (non-variadic) C parameters
    // Wasm value types for each named C parameter. Used at call sites to
    // coerce argument values (e.g. i32 → i64) so passing an integer
    // literal to a function whose parameter is i64 doesn't break
    // validation. Excludes any hidden trailing variadic spill-base param.
    std::vector<WasmVM::ValueType> paramTypes;
    // Parallel to `paramTypes`: each parameter's C type (null when unknown),
    // whose signedness the argument conversion needs (6.3.1.4).
    std::vector<wvmcc::parser::TypeNodePtr> paramTypeNodes;
};

// Variant type for different symbol kinds
using VarInfoStruct = std::variant<ScalarLocal, MemoryLocal, GlobalScalar, GlobalMem, FuncSymbol>;

class SymbolTable {
public:
    // Scope management
    void pushScope();
    void popScope();

    // Symbol definition and lookup
    bool define(const std::string& name, const VarInfoStruct& info);
    bool defineFunction(const std::string& name, const FuncSymbol& func);
    std::optional<VarInfoStruct> lookup(const std::string& name) const;
    std::optional<FuncSymbol> lookupFunction(const std::string& name) const;

    // Check if a symbol exists at any scope
    bool exists(const std::string& name) const;

private:
    // Scope stack
    std::vector<std::unordered_map<std::string, VarInfoStruct>> scopes_;
    std::vector<std::unordered_map<std::string, FuncSymbol>> funcScopes_;
};

} // namespace wvmcc::codegen
