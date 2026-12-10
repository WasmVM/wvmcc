// Shared helpers over WasmVM's type section, used by both codegen and link.
#pragma once

#include <WasmVM.hpp>

namespace wvmcc {

// WasmVM v1.5 made a type-section entry a `SubType`: a composite type that is a
// function, a struct or an array, that may name a supertype, and that may sit
// inside an explicit recursion group (`WasmModule::recs`). wvmcc emits function
// types only — always final, never with a supertype, never in a rec group — and
// its linker accepts nothing else. These helpers are the one place that
// assumption lives, so the code that interns and compares types does not have
// to restate it.

// A type-section entry in the only shape wvmcc produces or consumes.
inline bool isPlainFuncType(const WasmVM::SubType& entry) {
    return entry.is_func() && entry.final && entry.supers.empty();
}

// Index of an entry in `module.types` holding a function type equal to `ft`,
// appending one if there is none.
inline WasmVM::index_t internFuncType(WasmVM::WasmModule& module,
                                      const WasmVM::FuncType& ft) {
    for (WasmVM::index_t i = 0; i < (WasmVM::index_t)module.types.size(); ++i) {
        if (isPlainFuncType(module.types[i]) && module.types[i].func() == ft) {
            return i;
        }
    }
    module.types.push_back(WasmVM::SubType(ft));
    return (WasmVM::index_t)(module.types.size() - 1);
}

} // namespace wvmcc
