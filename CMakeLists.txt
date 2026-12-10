cmake_minimum_required(VERSION 3.16)
project(wvmcc VERSION 1.1.0)
set(PROJECT_ROOT ${CMAKE_CURRENT_LIST_DIR})
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED 20)
set(CMAKE_MODULE_PATH ${CMAKE_CURRENT_LIST_DIR}/cmake)

# Optional: enable sanitizers (AddressSanitizer + UBSAN) for debugging
option(ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(ENABLE_SANITIZERS)
    message(STATUS "Building with ASAN and UBSAN enabled")
    if(NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=address,undefined -fno-omit-frame-pointer -g")
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fsanitize=address,undefined -fno-omit-frame-pointer -g")
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fsanitize=address,undefined")
    endif()
endif()

# Find WasmVM dependency
find_package(WasmVM REQUIRED)

# The wasm -> wasm optimizer (git submodule, wasmvm/optimizations). It picks up
# the WASMVM_INCLUDE_DIR / WASMVM_LIBRARY found above, so it is compiled
# against the same WasmVM as wvmcc. Its own tools and tests are not built here.
if(NOT EXISTS ${CMAKE_CURRENT_LIST_DIR}/third_party/optimizations/CMakeLists.txt)
    message(FATAL_ERROR
        "third_party/optimizations is empty. Run: git submodule update --init")
endif()
add_subdirectory(third_party/optimizations EXCLUDE_FROM_ALL)

# Project layout
set(SRC_ROOT ${PROJECT_ROOT}/src)
file(GLOB_RECURSE WVMCC_SOURCES
	${SRC_ROOT}/exec/*.cpp
    ${SRC_ROOT}/pp/*.cpp
    ${SRC_ROOT}/parser/*.cpp
    ${SRC_ROOT}/codegen/*.cpp
    ${SRC_ROOT}/link/*.cpp
    ${SRC_ROOT}/opt/*.cpp
)

# Everything except the driver's main() is compiled once into wvmcc_core and
# linked into both the wvmcc driver and every unit test (#306), instead of each
# test target recompiling the heavy TUs it uses. It is a static library so a
# test pulls in only the members it references.
set(WVMCC_MAIN ${SRC_ROOT}/exec/main.cpp)
list(REMOVE_ITEM WVMCC_SOURCES ${WVMCC_MAIN})
if("${WVMCC_SOURCES}" MATCHES "/exec/main\\.cpp")
    message(FATAL_ERROR "exec/main.cpp must not be part of wvmcc_core")
endif()
add_library(wvmcc_core STATIC ${WVMCC_SOURCES})
target_include_directories(wvmcc_core PUBLIC ${WASMVM_INCLUDE_DIR})
target_link_directories(wvmcc_core PUBLIC ${WASMVM_LIBRARY_DIR})
target_link_libraries(wvmcc_core PUBLIC ${WASMVM_LIBRARY} WasmVM_opt)

add_executable(wvmcc ${WVMCC_MAIN})
target_link_libraries(wvmcc PRIVATE wvmcc_core)
target_compile_definitions(wvmcc PRIVATE WVMCC_VERSION="${PROJECT_VERSION}")
# #310, optimizations#10: the level wvmcc uses when no -O option is given.
# O0 builds a wvmcc that skips its optimizations unless told otherwise, as if
# every invocation passed -O0 (the AST passes and the wasm optimizer alike), so
# the whole test suite (and the runtime) can be run without them; for testing.
# Normal builds use O2.
set(WVMCC_DEFAULT_OPT_LEVEL "O2" CACHE STRING "Optimization level wvmcc uses when no -O option is given (O0, Os or O2)")
set_property(CACHE WVMCC_DEFAULT_OPT_LEVEL PROPERTY STRINGS O0 Os O2)
if(NOT WVMCC_DEFAULT_OPT_LEVEL MATCHES "^(O0|Os|O2)$")
    message(FATAL_ERROR "WVMCC_DEFAULT_OPT_LEVEL must be O0, Os or O2, not '${WVMCC_DEFAULT_OPT_LEVEL}'")
endif()
target_compile_definitions(wvmcc PRIVATE WVMCC_DEFAULT_OPT_LEVEL=${WVMCC_DEFAULT_OPT_LEVEL})
# The installed binary must still find the WasmVM shared library (its
# install_name is @rpath/libWasmVM.dylib on macOS) — keep the lib dir as an
# RPATH after install stripping.
set_target_properties(wvmcc PROPERTIES INSTALL_RPATH "${WASMVM_LIBRARY_DIR}")

install(TARGETS wvmcc RUNTIME DESTINATION bin COMPONENT programs)

# ============================================
# Runtime (libc) — M2-18
# ============================================
option(WVMCC_BUILD_RUNTIME "Build the libc runtime" ON)
if(WVMCC_BUILD_RUNTIME)
    add_subdirectory(runtime)
endif()

# ============================================
# Code Complexity Monitoring
# ============================================

# Find Python for complexity tools
find_package(Python3 COMPONENTS Interpreter)

if(Python3_FOUND)
    # Check if lizard is installed via pipx or pip
    execute_process(
        COMMAND lizard --version
        RESULT_VARIABLE LIZARD_CHECK
        OUTPUT_QUIET ERROR_QUIET
    )
    
    if(LIZARD_CHECK EQUAL 0)
        message(STATUS "Lizard complexity analyzer found")
        set(LIZARD_AVAILABLE TRUE)
    else()
        message(STATUS "Lizard not found. Install with: pipx install lizard")
        set(LIZARD_AVAILABLE FALSE)
    endif()
    
    # Complexity analysis target
    if(LIZARD_AVAILABLE)
        add_custom_target(complexity
            COMMAND lizard 
                ${SRC_ROOT}
                -l cpp
                --sort cyclomatic_complexity
                -w
            WORKING_DIRECTORY ${PROJECT_ROOT}
            COMMENT "Analyzing code complexity with Lizard..."
        )
        
        # Detailed complexity report
        add_custom_target(complexity-report
            COMMAND lizard 
                ${SRC_ROOT}
                -l cpp
                --sort cyclomatic_complexity
                -w
                -o ${CMAKE_BINARY_DIR}/complexity-report.html
                --html
            WORKING_DIRECTORY ${PROJECT_ROOT}
            COMMENT "Generating HTML complexity report..."
        )
        
        # Complexity check with thresholds
        add_custom_target(complexity-check
            COMMAND lizard 
                ${SRC_ROOT}
                -l cpp
                -C 15
                -L 1000
                -a 5
                -w
            WORKING_DIRECTORY ${PROJECT_ROOT}
            COMMENT "Checking complexity thresholds (CCN<15, Length<1000, Args<5)..."
        )
    endif()
endif()

# Tests
enable_testing()
add_subdirectory(tests)

# Convenience targets for the C17 standard-conformance suite (need `wasmvm` on
# PATH for the `run`/`stdout` rows).
#
#   check-supported — the GATE: every status-supported row must pass. Exits
#                     non-zero on any failure, so it is usable as a hard check.
#   check-partial   — INFORMATIONAL: runs the status-partial rows (intentionally
#                     incomplete features) and never fails the build. A row that
#                     now PASSES here is a promotion candidate — flip it to
#                     `supported` in tests/standard/scaffold/*.cmake + docs/standard/.
add_custom_target(check-supported
    COMMAND ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR}
            -L status-supported --output-on-failure
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    USES_TERMINAL
    VERBATIM
    COMMENT "Running status-supported conformance tests (GATE — must be 100%)...")

add_custom_target(check-partial
    COMMAND sh -c "${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR} -L status-partial --output-on-failure; exit 0"
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    USES_TERMINAL
    VERBATIM
    COMMENT "status-partial tests (informational; never fails — a PASS here is a promotion candidate)...")
# ============================================
# Packaging (CPack) — see the release runbook in the project wiki
# ============================================
include(${CMAKE_CURRENT_LIST_DIR}/cmake/pack.cmake)
