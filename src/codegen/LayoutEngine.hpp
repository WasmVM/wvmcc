#pragma once

#include <unordered_map>
#include <vector>
#include <cstdint>
#include <functional>
#include "../parser/AST.hpp"

namespace wvmcc::codegen {

// Per-field bit-field placement within its storage unit. byteOffset (in
// StructLayout::fieldOffsets) is the unit's offset; these describe the field's
// position inside it. LSB-first: bitOffset 0 is the least-significant bit.
struct BitFieldInfo {
    bool isBitfield = false;
    unsigned bitOffset = 0;   // first bit within the storage unit
    unsigned bitWidth = 0;    // field width in bits
    size_t storageSize = 0;   // access-unit size in bytes (1/2/4/8)
    bool isSigned = false;    // signed bit-fields sign-extend on load
};

struct StructLayout {
    size_t byteSize;
    size_t byteAlignment;
    std::vector<std::pair<std::string, size_t>> fieldOffsets; // name -> offset
    std::vector<std::pair<std::string, BitFieldInfo>> bitFields; // name -> bit info
};

class LayoutEngine {
public:
    // Compute layout for a struct or union
    StructLayout computeLayout(const wvmcc::parser::StructOrUnionSpecifier& structSpec);
    
    // Get cached layout for a struct/union (if already computed)
    std::optional<StructLayout> getCachedLayout(const wvmcc::parser::StructOrUnionSpecifier* structSpec);
    
    // Cache a computed layout
    void cacheLayout(const wvmcc::parser::StructOrUnionSpecifier* structSpec, const StructLayout& layout);

    // #301: the size and alignment of the type a member's typedef-name
    // specifiers name (TypeMap sets it from Semantic). False when unresolved.
    using TypedefSizer = std::function<bool(const wvmcc::parser::DeclarationSpecifiers&, size_t&, size_t&)>;
    void setTypedefSizer(TypedefSizer f) { typedefSizer_ = std::move(f); }

private:
    TypedefSizer typedefSizer_;
    // Map from struct/union specifiers to their computed layouts
    std::unordered_map<const wvmcc::parser::StructOrUnionSpecifier*, StructLayout> layoutCache_;
    
};

} // namespace wvmcc::codegen