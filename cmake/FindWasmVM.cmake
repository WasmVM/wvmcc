find_library(WASMVM_LIBRARY REQUIRED
    NAMES WasmVM
)
get_filename_component(WASMVM_LIBRARY_DIR ${WASMVM_LIBRARY} DIRECTORY)
find_path(WASMVM_INCLUDE_DIR REQUIRED
    NAMES WasmVM.hpp
    PATH_SUFFIXES WasmVM
)

# wvmcc requires WasmVM v1.7 or newer: the name section (#339) is written
# through v1.7's `WasmModule::names`. The wasm optimizer in
# third_party/optimizations needs v1.7 too, and checks `WASMVM_VERSION` in
# WasmVM.hpp itself; the same check is made here so the message names wvmcc.
# The probe below is kept as well: v1.5 made a type-section entry a `SubType`
# (the GC proposal's function / struct / array composite), turned `ValueType`
# into a struct and removed `RefType`, and the probe also catches headers and a
# library that came from different versions.
set(WVMCC_MIN_WASMVM 1.7)
file(STRINGS "${WASMVM_INCLUDE_DIR}/WasmVM.hpp" _wvmcc_wasmvm_version_line
    REGEX "^#define[ \t]+WASMVM_VERSION[ \t]+\"")
string(REGEX REPLACE "^#define[ \t]+WASMVM_VERSION[ \t]+\"v?([^\"]+)\".*" "\\1"
    _wvmcc_wasmvm_version "${_wvmcc_wasmvm_version_line}")
if(NOT _wvmcc_wasmvm_version OR _wvmcc_wasmvm_version VERSION_LESS WVMCC_MIN_WASMVM)
    message(FATAL_ERROR
        "The WasmVM found at ${WASMVM_INCLUDE_DIR} is v${_wvmcc_wasmvm_version}.\n"
        "wvmcc needs v${WVMCC_MIN_WASMVM} or newer.\n"
        "Install a v${WVMCC_MIN_WASMVM}+ package from https://github.com/WasmVM/WasmVM/releases,"
        " or point CMake at a newer build with -DWASMVM_INCLUDE_DIR=... and"
        " -DWASMVM_LIBRARY=...")
endif()
unset(_wvmcc_wasmvm_version_line)
unset(_wvmcc_wasmvm_version)

include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_INCLUDES ${WASMVM_INCLUDE_DIR})
# `SubType::func()` is out of line, so the probe links as well as compiles —
# which also catches headers and library that came from different versions.
set(CMAKE_REQUIRED_LIBRARIES ${WASMVM_LIBRARY})
set(CMAKE_REQUIRED_QUIET TRUE)
check_cxx_source_compiles("
#include <WasmVM.hpp>
int main(){
    WasmVM::WasmModule m;
    WasmVM::SubType t{WasmVM::FuncType{}};
    m.types.push_back(t);
    return m.types[0].func().params.size() + m.recs.size();
}
" WASMVM_HAS_SUBTYPE)
unset(CMAKE_REQUIRED_INCLUDES)
unset(CMAKE_REQUIRED_LIBRARIES)
unset(CMAKE_REQUIRED_QUIET)

if(NOT WASMVM_HAS_SUBTYPE)
    message(FATAL_ERROR
        "The WasmVM found at ${WASMVM_INCLUDE_DIR} has no WasmVM::SubType.\n"
        "wvmcc needs v${WVMCC_MIN_WASMVM} or newer; headers and library may come from different versions.\n"
        "Install a v${WVMCC_MIN_WASMVM}+ package from https://github.com/WasmVM/WasmVM/releases,"
        " or point CMake at a newer build with -DWASMVM_INCLUDE_DIR=... and"
        " -DWASMVM_LIBRARY=...")
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(WasmVM REQUIRED_VARS WASMVM_INCLUDE_DIR WASMVM_LIBRARY_DIR WASMVM_LIBRARY)
