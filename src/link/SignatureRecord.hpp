#pragma once

#include <cstdint>
#include <string>

namespace wvmcc::link {

// One function carrying __attribute__((wvmcc_signature)), described
// in C terms for a tool that generates bindings to another language. Written to
// the `wvmcc.signatures` custom section of an object, a freestanding module and
// a linked module (layout and the signature grammar: docs/object-format.md).
struct SignatureRecord {
    enum Kind : uint8_t {
        // Defined in this module and exported; `name` is the export name.
        Exported = 0,
        // Declared here and defined elsewhere; `name` is the C name.
        Declared = 1,
    };
    Kind kind = Exported;
    std::string name;
    std::string signature;
};

} // namespace wvmcc::link
