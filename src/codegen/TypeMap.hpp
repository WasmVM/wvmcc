#pragma once

#include <cstdint>
#include "LayoutEngine.hpp"
#include "../parser/AST.hpp"
#include <WasmVM.hpp>

namespace wvmcc::parser { class Semantic; }

namespace wvmcc::codegen {

// The declared name of a struct/union member, or "" if it has none (an
// anonymous member, or an abstract declarator).
//
// Not interchangeable with `decl->id.name`: only an *Identifier* declarator
// carries the name at its top level. `int arr[2]` and `int *p` are Array and
// Pointer declarators wrapping the identifier, so their top-level `id.name` is
// empty and the name must be found by walking `inner`. Reading `id.name`
// directly therefore silently skips exactly the members whose type is
// interesting -- see the note on the struct-member loops in FunctionCodegen.
std::string declaratorName(const wvmcc::parser::DeclaratorPtr& decl);

class TypeMap {
public:
    // Optional semantic context used to resolve typedef-name member types
    // (e.g. `FILE *`, `size_t`) in getFieldType. When unset, getFieldType
    // falls back to a typedef-unaware reconstruction.
    void setSemantic(const wvmcc::parser::Semantic* s);

    // Convert a C type node to Wasm type
    WasmVM::ValueType toWasmType(const wvmcc::parser::TypeNodePtr& type) const;
    
    // Get the byte size of a type
    size_t byteSize(const wvmcc::parser::TypeNodePtr& type) const;

    // Whether an integer scalar type is unsigned (e.g. controls narrow-load
    // extension and integer-narrowing cast behaviour).
    bool isUnsignedScalarInteger(const wvmcc::parser::TypeNodePtr& type) const;
    
    // Get the byte alignment of a type
    size_t byteAlignment(const wvmcc::parser::TypeNodePtr& type) const;
    
    // Check if a type is memory resident (struct, union, array)
    bool isMemoryResident(const wvmcc::parser::TypeNodePtr& type) const;
    
    // Create a load instruction for a type with specified memory index
    WasmVM::WasmInstr makeLoad(const wvmcc::parser::TypeNodePtr& type, uint8_t memidx) const;
    
    // Create a store instruction for a type with specified memory index
    WasmVM::WasmInstr makeStore(const wvmcc::parser::TypeNodePtr& type, uint8_t memidx) const;

    // Get the byte offset of a named field in a struct/union type
    size_t getFieldOffset(const wvmcc::parser::TypeNodePtr& type, const std::string& fieldName) const;

    // Bit-field placement for a named field, or an unset BitFieldInfo (isBitfield
    // == false) when the field is an ordinary (non-bit-field) member.
    BitFieldInfo getFieldBitInfo(const wvmcc::parser::TypeNodePtr& type, const std::string& fieldName) const;

    // Get the TypeNode of a named field in a struct/union type (nullptr if not found)
    wvmcc::parser::TypeNodePtr getFieldType(const wvmcc::parser::TypeNodePtr& type, const std::string& fieldName) const;

    // #197: one member of a struct/union in declaration order. An anonymous
    // struct/union member is one member of its own (6.7.2.1p13 makes its
    // members members of the containing type, but in an initializer it takes
    // a position, as any aggregate member does); its name is empty.
    struct MemberSlot {
        std::string name;
        wvmcc::parser::TypeNodePtr type;
        size_t offset = 0;
        // #208: for a bit-field, its place inside the storage unit at `offset`.
        BitFieldInfo bit{};
    };
    std::vector<MemberSlot> getMemberSlots(const wvmcc::parser::TypeNodePtr& type) const;

    // #197: the slots a member designator `.name` passes through: the index of
    // `name` among getMemberSlots(type), or, for a member of an anonymous
    // member, that member's index followed by the path inside it. Empty when
    // no member has that name.
    std::vector<size_t> findMemberPath(const wvmcc::parser::TypeNodePtr& type,
                                       const std::string& name) const;
    
private:
    // Helper to get the base type for a node
    WasmVM::ValueType getBaseType(const wvmcc::parser::TypeNodePtr& type) const;

    
    
    mutable LayoutEngine layoutEngine_;
    const wvmcc::parser::Semantic* semantic_ = nullptr;
    // #295 D3: the bound of a VLA type whose size byteSize was asked for (it
    // returns the element size there); FunctionCodegen reports it as an
    // internal error.
    mutable const wvmcc::parser::Expr* vlaSizeQuery_ = nullptr;
public:
    const wvmcc::parser::Expr* takeVlaSizeQuery() const {
        auto e = vlaSizeQuery_; vlaSizeQuery_ = nullptr; return e;
    }
};

} // namespace wvmcc::codegen