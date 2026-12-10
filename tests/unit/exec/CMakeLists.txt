add_executable(wvmcc-preprocess-only-test preprocess_only_test.cpp)
add_dependencies(wvmcc-preprocess-only-test wvmcc)
add_test(NAME preprocess-only COMMAND wvmcc-preprocess-only-test)

add_executable(wvmcc-sysroot-resolve-test sysroot_resolve_test.cpp)
target_link_libraries(wvmcc-sysroot-resolve-test PRIVATE wvmcc_core)
target_include_directories(wvmcc-sysroot-resolve-test PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
add_test(NAME sysroot-resolve COMMAND wvmcc-sysroot-resolve-test)

add_executable(wvmcc-cli-flags-test cli_flags_test.cpp)
add_dependencies(wvmcc-cli-flags-test wvmcc)
add_test(NAME cli-flags COMMAND wvmcc-cli-flags-test)

# #80: preprocessor/parser errors force a non-zero exit (warnings do not).
add_executable(wvmcc-diagnostic-exit-status-test diagnostic_exit_status_test.cpp)
add_dependencies(wvmcc-diagnostic-exit-status-test wvmcc)
add_test(NAME diagnostic-exit-status COMMAND wvmcc-diagnostic-exit-status-test)

# #28: enhanced diagnostics — file:line:col header, source snippet + caret, hint.
add_executable(wvmcc-diagnostic-caret-test diagnostic_caret_test.cpp)
add_dependencies(wvmcc-diagnostic-caret-test wvmcc)
add_test(NAME diagnostic-caret COMMAND wvmcc-diagnostic-caret-test)

# #27: comprehensive error handling — call-site type mismatch is a named
# located error, no cascading diagnostics, per-function recovery, and valid
# implicit conversions never rejected.
add_executable(wvmcc-error-handling-test error_handling_test.cpp)
add_dependencies(wvmcc-error-handling-test wvmcc)
add_test(NAME error-handling COMMAND wvmcc-error-handling-test)

# #129: unknown options are errors; -D/-U define and undefine macros before
# the first line, in order, on every driver path.
add_executable(wvmcc-macro-define-flags-test macro_define_flags_test.cpp)
add_dependencies(wvmcc-macro-define-flags-test wvmcc)
add_test(NAME macro-define-flags COMMAND wvmcc-macro-define-flags-test)

# #172: __STDC_HOSTED__ is 1 in the default (Linkable) mode, 0 under
# -ffreestanding.
add_executable(wvmcc-stdc-hosted-test stdc_hosted_test.cpp)
add_dependencies(wvmcc-stdc-hosted-test wvmcc)
add_test(NAME stdc-hosted COMMAND wvmcc-stdc-hosted-test)

# #152: a multi-TU final module exports only its interface, whether its TUs
# arrive as objects, in-memory sources or libc.a members.
add_executable(wvmcc-link-exports-test link_exports_test.cpp)
add_dependencies(wvmcc-link-exports-test wvmcc runtime)
target_include_directories(wvmcc-link-exports-test PRIVATE ${WASMVM_INCLUDE_DIR})
target_link_directories(wvmcc-link-exports-test PRIVATE ${WASMVM_LIBRARY_DIR})
target_link_libraries(wvmcc-link-exports-test PRIVATE ${WASMVM_LIBRARY})
target_compile_definitions(wvmcc-link-exports-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_INCDIR="${CMAKE_SOURCE_DIR}/runtime/include"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
# Same cache variable tests/standard looks up; that directory is added after
# this one, so find it here too (its own find_program then reuses the result).
find_program(WASMVM_EXECUTABLE NAMES wasmvm)
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-link-exports-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
else()
    message(STATUS "wasmvm not found — link-exports skips its run check")
endif()
add_test(NAME link-exports COMMAND wvmcc-link-exports-test)
# Tests whose run checks need wasmvm exit 77 without it, so ctest shows
# Skipped rather than Passed (#165).
set_tests_properties(link-exports PROPERTIES SKIP_RETURN_CODE 77)

# #153: an opaque dereference whose nibble is above the TU's highest imported
# memidx traps instead of reading or writing mem[0].
add_executable(wvmcc-link-memidx-bound-test link_memidx_bound_test.cpp)
add_dependencies(wvmcc-link-memidx-bound-test wvmcc runtime)
target_compile_definitions(wvmcc-link-memidx-bound-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-link-memidx-bound-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME link-memidx-bound COMMAND wvmcc-link-memidx-bound-test)
set_tests_properties(link-memidx-bound PROPERTIES SKIP_RETURN_CODE 77)

# #333: code using wvmcc_memspace(N) claims runs correctly, a wrong claim traps
# under --check-memory-claims, and a claim alone imports its memory when linked.
add_executable(wvmcc-memspace-claim-run-test memspace_claim_run_test.cpp)
add_dependencies(wvmcc-memspace-claim-run-test wvmcc runtime)
target_compile_definitions(wvmcc-memspace-claim-run-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-memspace-claim-run-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME memspace-claim-run COMMAND wvmcc-memspace-claim-run-test)
set_tests_properties(memspace-claim-run PROPERTIES SKIP_RETURN_CODE 77)

# #251: a static pointer to a wvmcc_memidx(N) object carries the tag N, in one
# TU and across separately compiled objects (reloc.DATAPTR, reloc.DATASYM).
add_executable(wvmcc-link-memidx-static-addr-test link_memidx_static_addr_test.cpp)
add_dependencies(wvmcc-link-memidx-static-addr-test wvmcc runtime)
target_compile_definitions(wvmcc-link-memidx-static-addr-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-link-memidx-static-addr-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME link-memidx-static-addr COMMAND wvmcc-link-memidx-static-addr-test)
# Without wasmvm the test checks nothing; it exits 77 so ctest shows Skipped.
set_tests_properties(link-memidx-static-addr PROPERTIES SKIP_RETURN_CODE 77)

# #164: data-segment address constants are rebased when their TU is a
# separately compiled object (or archive member) that is not first in the link.
add_executable(wvmcc-link-dataseg-reloc-test link_dataseg_reloc_test.cpp)
add_dependencies(wvmcc-link-dataseg-reloc-test wvmcc runtime)
target_compile_definitions(wvmcc-link-dataseg-reloc-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib"
    WASMVM_AR_EXE="${WASMVM_AR}")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-link-dataseg-reloc-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME link-dataseg-reloc COMMAND wvmcc-link-dataseg-reloc-test)
# Without wasmvm the test checks nothing; it exits 77 so ctest shows Skipped.
set_tests_properties(link-dataseg-reloc PROPERTIES SKIP_RETURN_CODE 77)

# #169: data aligned above 8 keeps its alignment across a link (the
# wvmcc.data-align section); objects without the section link as before.
add_executable(wvmcc-link-data-align-test link_data_align_test.cpp)
add_dependencies(wvmcc-link-data-align-test wvmcc runtime)
target_compile_definitions(wvmcc-link-data-align-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib"
    WASMVM_AR_EXE="${WASMVM_AR}")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-link-data-align-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME link-data-align COMMAND wvmcc-link-data-align-test)
set_tests_properties(link-data-align PROPERTIES SKIP_RETURN_CODE 77)

# #163: libc malloc grows mem[0]; failure (max reached, size overflow) is
# NULL/ENOMEM, not a trap.
add_executable(wvmcc-malloc-grow-test malloc_grow_test.cpp)
add_dependencies(wvmcc-malloc-grow-test wvmcc runtime)
target_compile_definitions(wvmcc-malloc-grow-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_INCDIR="${CMAKE_SOURCE_DIR}/runtime/include"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-malloc-grow-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME malloc-grow COMMAND wvmcc-malloc-grow-test)
set_tests_properties(malloc-grow PROPERTIES SKIP_RETURN_CODE 77)

# #162: a program grows mem[0] and mem[3]; growing past --max-memory gives -1.
add_executable(wvmcc-memory-grow-test memory_grow_test.cpp)
add_dependencies(wvmcc-memory-grow-test wvmcc runtime)
target_compile_definitions(wvmcc-memory-grow-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-memory-grow-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME memory-grow COMMAND wvmcc-memory-grow-test)
set_tests_properties(memory-grow PROPERTIES SKIP_RETURN_CODE 77)

# #322: case `sizeof obj` dispatches right; an enumeration constant selects a memory.
add_executable(wvmcc-ice-context-test ice_context_test.cpp)
add_dependencies(wvmcc-ice-context-test wvmcc runtime)
target_compile_definitions(wvmcc-ice-context-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-ice-context-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME ice-context COMMAND wvmcc-ice-context-test)
set_tests_properties(ice-context PROPERTIES SKIP_RETURN_CODE 77)

# #338: a constant shift with operands of different widths folds to what -O0 computes.
add_executable(wvmcc-shift-fold-runtime-test shift_fold_runtime_test.cpp)
add_dependencies(wvmcc-shift-fold-runtime-test wvmcc runtime)
target_compile_definitions(wvmcc-shift-fold-runtime-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-shift-fold-runtime-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME shift-fold-runtime COMMAND wvmcc-shift-fold-runtime-test)
set_tests_properties(shift-fold-runtime PROPERTIES SKIP_RETURN_CODE 77)

# #300: the shadow stack grows upward and mem[1] grows on demand (R1-R8).
add_executable(wvmcc-stack-grow-test stack_grow_test.cpp)
add_dependencies(wvmcc-stack-grow-test wvmcc runtime)
target_compile_definitions(wvmcc-stack-grow-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_INCDIR="${CMAKE_SOURCE_DIR}/runtime/include"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-stack-grow-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME stack-grow COMMAND wvmcc-stack-grow-test)
set_tests_properties(stack-grow PROPERTIES SKIP_RETURN_CODE 77)

# #155: an early return restores the function's whole shadow-stack frame, not
# only the part laid out before it.
add_executable(wvmcc-early-return-frame-test early_return_frame_test.cpp)
add_dependencies(wvmcc-early-return-frame-test wvmcc runtime)
target_compile_definitions(wvmcc-early-return-frame-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_INCDIR="${CMAKE_SOURCE_DIR}/runtime/include"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-early-return-frame-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME early-return-frame COMMAND wvmcc-early-return-frame-test)
set_tests_properties(early-return-frame PROPERTIES SKIP_RETURN_CODE 77)

# #190: --ast terminates on self- and mutually referencing struct/union types
# (a reference is printed instead of expanding the tag again). Rows run under a
# file-size limit; the timeout backstops a reintroduced endless expansion.
add_executable(wvmcc-ast-self-reference-test ast_self_reference_test.cpp)
add_dependencies(wvmcc-ast-self-reference-test wvmcc)
target_compile_definitions(wvmcc-ast-self-reference-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>")
add_test(NAME ast-self-reference COMMAND wvmcc-ast-self-reference-test)
set_tests_properties(ast-self-reference PROPERTIES TIMEOUT 30)

# #309: -v reports per-function instruction counts and the module size.
add_executable(wvmcc-code-stats-test code_stats_test.cpp)
add_dependencies(wvmcc-code-stats-test wvmcc)
target_compile_definitions(wvmcc-code-stats-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>")
add_test(NAME code-stats COMMAND wvmcc-code-stats-test)

# #310, optimizations#10: -O0, -Os and -O2 are accepted on every driver path;
# other -O forms are unknown options.
add_executable(wvmcc-opt-flag-test opt_flag_test.cpp)
add_dependencies(wvmcc-opt-flag-test wvmcc)
target_compile_definitions(wvmcc-opt-flag-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>")
add_test(NAME opt-flag COMMAND wvmcc-opt-flag-test)

add_executable(wvmcc-diag-before-passes-test diag_before_passes_test.cpp)
add_dependencies(wvmcc-diag-before-passes-test wvmcc)
target_compile_definitions(wvmcc-diag-before-passes-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>")
add_test(NAME diag-before-passes COMMAND wvmcc-diag-before-passes-test)

# #339: the name section is written by default (C names at the right indices,
# on objects and on linked modules at -O0 and optimized); -s / --strip-names
# leave it out.
add_executable(wvmcc-name-section-test name_section_test.cpp)
add_dependencies(wvmcc-name-section-test wvmcc runtime)
target_include_directories(wvmcc-name-section-test PRIVATE ${WASMVM_INCLUDE_DIR})
target_link_directories(wvmcc-name-section-test PRIVATE ${WASMVM_LIBRARY_DIR})
target_link_libraries(wvmcc-name-section-test PRIVATE ${WASMVM_LIBRARY})
target_compile_definitions(wvmcc-name-section-test PRIVATE WVMCC_EXE="$<TARGET_FILE:wvmcc>")
add_test(NAME name-section COMMAND wvmcc-name-section-test)

# wvmcc#344: shadow-stack frames reach the optimizer run on the linked module
# (wvmcc.frames in objects, in memory for TUs linked from source).
add_executable(wvmcc-link-frames-test link_frames_test.cpp)
add_dependencies(wvmcc-link-frames-test wvmcc runtime)
target_include_directories(wvmcc-link-frames-test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(wvmcc-link-frames-test PRIVATE wvmcc_core)
target_compile_definitions(wvmcc-link-frames-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib"
    WASMVM_AR_EXE="${WASMVM_AR}")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-link-frames-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME link-frames COMMAND wvmcc-link-frames-test)
set_tests_properties(link-frames PROPERTIES SKIP_RETURN_CODE 77)

# Functions marked wvmcc_signature are described in C terms in a
# wvmcc.signatures section of objects, freestanding and linked modules.
add_executable(wvmcc-signatures-test signatures_test.cpp)
add_dependencies(wvmcc-signatures-test wvmcc runtime)
target_include_directories(wvmcc-signatures-test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(wvmcc-signatures-test PRIVATE wvmcc_core)
target_compile_definitions(wvmcc-signatures-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
add_test(NAME signatures COMMAND wvmcc-signatures-test)

# wvmcc#340: a tagged access to the function's own frame folds to one access
# (mem[1] declared with address_bound 2^60).
add_executable(wvmcc-tag-fold-test tag_fold_test.cpp)
add_dependencies(wvmcc-tag-fold-test wvmcc runtime)
target_include_directories(wvmcc-tag-fold-test PRIVATE ${WASMVM_INCLUDE_DIR})
target_link_directories(wvmcc-tag-fold-test PRIVATE ${WASMVM_LIBRARY_DIR})
target_link_libraries(wvmcc-tag-fold-test PRIVATE ${WASMVM_LIBRARY})
target_compile_definitions(wvmcc-tag-fold-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-tag-fold-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME tag-fold COMMAND wvmcc-tag-fold-test)
set_tests_properties(tag-fold PROPERTIES SKIP_RETURN_CODE 77)

# wvmcc#341: the tag comes from the root pointer, so it is computed once per
# pointer (O2: once in `set`, none inside `sum`'s loop).
add_executable(wvmcc-root-tag-test root_tag_test.cpp)
add_dependencies(wvmcc-root-tag-test wvmcc runtime)
target_include_directories(wvmcc-root-tag-test PRIVATE ${WASMVM_INCLUDE_DIR})
target_link_directories(wvmcc-root-tag-test PRIVATE ${WASMVM_LIBRARY_DIR})
target_link_libraries(wvmcc-root-tag-test PRIVATE ${WASMVM_LIBRARY})
target_compile_definitions(wvmcc-root-tag-test PRIVATE
    WVMCC_EXE="$<TARGET_FILE:wvmcc>"
    RUNTIME_LIBDIR="${CMAKE_BINARY_DIR}/runtime/lib")
if(WASMVM_EXECUTABLE)
    target_compile_definitions(wvmcc-root-tag-test PRIVATE
        WASMVM_EXE="${WASMVM_EXECUTABLE}")
endif()
add_test(NAME root-tag COMMAND wvmcc-root-tag-test)
set_tests_properties(root-tag PROPERTIES SKIP_RETURN_CODE 77)
