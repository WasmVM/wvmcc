# tests/standard — C17 standard-compliance test suite.
#
# Materializes the catalog in docs/standard/ (one row -> one assertion). Verify
# modes, one helper each below:
#   static-assert  compile-only in `-ffreestanding` against runtime/include;
#                  passes iff wvmcc compiles the TU (all `_Static_assert`s held).
#   run / run2     compile (one or two TUs), link against libc.a, run on wasmvm;
#                  passes iff `main` returns 0. run-abort expects a non-zero exit.
#   stdout/stderr  run on wasmvm and compare the stream with an .expected file.
#   compile-fail   passes iff wvmcc rejects the TU (non-zero exit).
# The run-based modes are skipped when wasmvm is not found.
#
# NOTE: compile-time header-constant suites are bundled one file per header
# (e.g. libc/limits.c covers every LIBC-limits-* row); runtime function rows
# will be one file per entity per docs/standard/README.md.

set(RUNTIME_INCDIR ${CMAKE_SOURCE_DIR}/runtime/include)

# add_standard_static_assert(<name> <source>)
#   Registers a compile-only freestanding test. Passes iff wvmcc exits 0.
function(add_standard_static_assert name source)
    set(status supported)
    if(ARGC GREATER 2)
        set(status "${ARGV2}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
                ${source} -o ${out}
    )
    set_tests_properties(std-${name} PROPERTIES
        LABELS "standard;static-assert;status-${status}" TIMEOUT 30)
endfunction()

# --- §7.10 <limits.h> / §7.20 <stdint.h> / §7.18 <stdbool.h> ---
# These cover the integer-constant-MACRO rows (values, #if-usability).
#
# Scope notes (both former blockers are resolved):
#  - Type-WIDTH / signedness / alignment rows (sizeof/_Alignof/casts in an ICE)
#    were blocked on #81 (fixed) — the width checks in <stddef.h>/<stdint.h>/
#    <stdbool.h> are live in the generated scaffold.
#  - §7.7 <float.h>, §7.9 <iso646.h>, §7.15 <stdalign.h>, §7.23 <stdnoreturn.h>
#    (freestanding-required, 4p6) are now in runtime/include; their rows are
#    `supported` and materialized in scaffold/libc.cmake.
add_standard_static_assert(libc-limits  ${CMAKE_CURRENT_SOURCE_DIR}/libc/limits.c)
add_standard_static_assert(libc-stdint  ${CMAKE_CURRENT_SOURCE_DIR}/libc/stdint.c)
add_standard_static_assert(libc-stdbool ${CMAKE_CURRENT_SOURCE_DIR}/libc/stdbool.c)

# --- `exit` Verify mode: compile, link against libc.a, run on wasmvm ---
# A test passes iff the linked module runs and `main` returns 0 (the program
# returns non-zero on its first failed assertion). Skipped if wasmvm is not on
# PATH.
set(RUNTIME_LIBDIR ${CMAKE_BINARY_DIR}/runtime/lib)
find_program(WASMVM_EXECUTABLE NAMES wasmvm)
if(NOT WASMVM_EXECUTABLE)
    message(STATUS "wasmvm not found — skipping tests/standard `exit` rows")
endif()

# add_standard_run_test(<name> <source>)
function(add_standard_run_test name source)
    if(NOT WASMVM_EXECUTABLE)
        return()
    endif()
    set(status supported)
    if(ARGC GREATER 2)
        set(status "${ARGV2}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${source}' -L '${RUNTIME_LIBDIR}' -lc -o '${out}' && '${WASMVM_EXECUTABLE}' '${out}'"
    )
    set_tests_properties(std-${name} PROPERTIES
        LABELS "standard;run;status-${status}" TIMEOUT 15)
endfunction()

# add_standard_run_abort_test(<name> <source> [status]) — like add_standard_run
# _test but the program is expected to ABORT: it passes iff compilation succeeds
# and the module exits NON-ZERO (e.g. a failed `assert` raising SIGABRT). Used
# for rows whose conforming behavior is termination, which a plain exit-0 run
# test cannot express.
function(add_standard_run_abort_test name source)
    if(NOT WASMVM_EXECUTABLE)
        return()
    endif()
    set(status supported)
    if(ARGC GREATER 2)
        set(status "${ARGV2}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${source}' -L '${RUNTIME_LIBDIR}' -lc -o '${out}' && ! '${WASMVM_EXECUTABLE}' '${out}'"
    )
    set_tests_properties(std-${name} PROPERTIES
        LABELS "standard;run;status-${status}" TIMEOUT 15)
endfunction()

# add_standard_run_test2(<name> <src1> <src2> [status]) — two-TU link+run (for
# cross-translation-unit linkage/compatibility rows).
function(add_standard_run_test2 name src1 src2)
    if(NOT WASMVM_EXECUTABLE)
        return()
    endif()
    set(status supported)
    if(ARGC GREATER 3)
        set(status "${ARGV3}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${src1}' '${src2}' -L '${RUNTIME_LIBDIR}' -lc -o '${out}' && '${WASMVM_EXECUTABLE}' '${out}'"
    )
    set_tests_properties(std-${name} PROPERTIES
        LABELS "standard;run;status-${status}" TIMEOUT 15)
endfunction()

# §7.4 <ctype.h> — static-inline classification/mapping; no libc TU, so robust
# on WasmVM. (isblank is registered by the generated scaffold.)
foreach(fn isdigit isalpha isalnum isupper islower isxdigit isspace
           iscntrl isprint isgraph ispunct tolower toupper)
    add_standard_run_test(libc-ctype-${fn} ${CMAKE_CURRENT_SOURCE_DIR}/libc/ctype/${fn}.c)
endforeach()

# §7.24 <string.h>. These were once kept to short inputs and a tiny call graph
# because the interpreter was thought to trap on string.c's i64/size_t loops
# otherwise (#132). A deliberately wide program — long inputs, most of string.c
# retained — now passes on both the v1.5 interpreter and the older one the note
# was written against, so the restriction no longer reproduces and the rows
# cover the real range.
add_standard_run_test(libc-string-strlen ${CMAKE_CURRENT_SOURCE_DIR}/libc/string/strlen.c)
add_standard_run_test(libc-string-strcmp ${CMAKE_CURRENT_SOURCE_DIR}/libc/string/strcmp.c)
add_standard_run_test(libc-string-copy-search ${CMAKE_CURRENT_SOURCE_DIR}/libc/string/copy_search.c)

# #158: each `?:` arm converts to the common type with its own signedness.
add_standard_run_test(lang-6.5.15-unsigned-arm ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.15_unsigned_arm_conversion.c)

# #316: a narrow unsigned operand promotes to int (signed comparison), and a
# shift's operands are promoted separately (result = promoted left operand).
add_standard_run_test(lang-6.3.1.1-narrow-unsigned ${CMAKE_CURRENT_SOURCE_DIR}/language/6.3_conversions/6.3.1.1_narrow_unsigned_promotes_to_int.c)
add_standard_run_test(lang-6.5.7-mixed-width ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.7_mixed_width_operands.c)

# #325: an unsigned int bit-field narrower than int promotes to int.
add_standard_run_test(lang-6.3.1.1-bitfield-promotion ${CMAKE_CURRENT_SOURCE_DIR}/language/6.3_conversions/6.3.1.1_bitfield_promotes_to_int.c)

# #335: `sizeof` of an enumeration constant is sizeof(int), with and without -O0.
set(_se ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_sizeof_enumeration_constant.c)
add_standard_run_test(lang-6.5.3.4-sizeof-enumeration-constant ${_se})
if(WASMVM_EXECUTABLE)
    set(_seo ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.3.4-sizeof-enumeration-constant-O0.wasm)
    add_test(
        NAME std-lang-6.5.3.4-sizeof-enumeration-constant-O0
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -O0 -isystem '${RUNTIME_INCDIR}' '${_se}' -L '${RUNTIME_LIBDIR}' -lc -o '${_seo}' && '${WASMVM_EXECUTABLE}' '${_seo}'"
    )
    set_tests_properties(std-lang-6.5.3.4-sizeof-enumeration-constant-O0 PROPERTIES
        LABELS "standard;run;status-supported" TIMEOUT 15)
endif()

# #161: a string literal initializes a static-duration pointer (an address constant).
add_standard_run_test(lang-6.6-string-literal-address ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_string_literal_address.c)
# #228: floating arithmetic constant expressions in static initializers are
# folded to the values the generated code computes at run time (6.6p7, p8).
add_standard_run_test(lang-6.6-05-floating-folding ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_floating_constant_folding.c)
# #229: an integer constant cast to a pointer type initializes a static
# pointer with that value (6.6p9, 6.3.2.3p5), including SIG_ERR / SIG_IGN.
add_standard_run_test(lang-6.6-06-integer-cast-to-pointer ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_integer_cast_to_pointer.c)

# #220: the address of an object another TU defines, in a static initializer
# (reloc.DATASYM): two sources linked together, the same TUs compiled with -c
# and linked as objects, an object in a libc archive member, and an object no
# input defines (a link error).
set(_xa ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_extern_address)
add_standard_run_test2(lang-6.6-06-extern-address ${_xa}_tu1.c ${_xa}_tu2.c)
if(WASMVM_EXECUTABLE)
    set(_xo ${CMAKE_CURRENT_BINARY_DIR}/lang-6.6-06-extern-address-objects)
    add_test(
        NAME std-lang-6.6-06-extern-address-objects
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -c '${_xa}_tu1.c' -o '${_xo}-1.o' && $<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -c '${_xa}_tu2.c' -o '${_xo}-2.o' && $<TARGET_FILE:wvmcc> '${_xo}-1.o' '${_xo}-2.o' -L '${RUNTIME_LIBDIR}' -lc -o '${_xo}.wasm' && '${WASMVM_EXECUTABLE}' '${_xo}.wasm'"
    )
    set_tests_properties(std-lang-6.6-06-extern-address-objects PROPERTIES
        LABELS "standard;run;status-supported" TIMEOUT 30)
endif()
add_standard_run_test(lang-6.6-06-extern-address-libc ${_xa}_libc.c)
add_test(
    NAME std-lang-6.6-06-extern-address-undefined
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} ${_xa}_undefined.c
            -L ${RUNTIME_LIBDIR} -lc
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.6-06-extern-address-undefined.wasm
)
set_tests_properties(std-lang-6.6-06-extern-address-undefined PROPERTIES
    PASS_REGULAR_EXPRESSION "error: undefined reference to 'env\\.nowhere_defined'"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #227: the address of an object defined later in the TU is an address
# constant (6.6p9).
add_standard_run_test(lang-6.6-06-address-constant-later-definition ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_address_constant_later_definition.c)
# #256: a static initializer semantic analysis accepts but codegen cannot
# encode yet zero-initializes the object and draws a warning at the
# initializer; the compile succeeds. The row asserts the warning's text and
# line:col, exactly one warning, exit 0, and the zero value. Controls: an
# encodable initializer and one encoded on the #227 retry draw no warning; a
# non-constant initializer is still an error.
set(_ui ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_unencodable_initializer)
set(_uo ${CMAKE_CURRENT_BINARY_DIR}/lang-6.6-unencodable-initializer)
if(WASMVM_EXECUTABLE)
    add_test(
        NAME std-lang-6.6-unencodable-initializer-warning
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${_ui}.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_uo}.wasm' 2>&1 && '${WASMVM_EXECUTABLE}' '${_uo}.wasm' && echo unencodable-initializer-ran"
    )
    set_tests_properties(std-lang-6.6-unencodable-initializer-warning PROPERTIES
        # `.` stands for the message's `;`, which would split the property
        # into two alternative regexes.
        PASS_REGULAR_EXPRESSION "6\\.6_unencodable_initializer\\.c:9:36: warning: initializer of 's' cannot be encoded by wvmcc yet. the object is zero-initialized.*unencodable-initializer-ran"
        FAIL_REGULAR_EXPRESSION "warning:.*warning:;error:"
        LABELS "standard;run;status-supported" TIMEOUT 30)
    add_test(
        NAME std-lang-6.6-unencodable-initializer-controls
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${_ui}_controls.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_uo}-controls.wasm' 2>&1 && '${WASMVM_EXECUTABLE}' '${_uo}-controls.wasm'"
    )
    set_tests_properties(std-lang-6.6-unencodable-initializer-controls PROPERTIES
        FAIL_REGULAR_EXPRESSION "warning:|error:"
        LABELS "standard;run;status-supported" TIMEOUT 30)
endif()
add_test(
    NAME std-lang-6.6-unencodable-initializer-nonconstant
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${_ui}_nonconstant.c -o ${_uo}-nonconstant.wasm
)
set_tests_properties(std-lang-6.6-unencodable-initializer-nonconstant PROPERTIES
    PASS_REGULAR_EXPRESSION "6\\.6_unencodable_initializer_nonconstant\\.c:5:9: error: initializer element is not a compile-time constant"
    FAIL_REGULAR_EXPRESSION "warning:;error:.*error:"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #280: wvmcc accepts no other forms of constant expressions (6.6p10 not
# used): a comparison of floating operands (rows 1-7) and a subscripted string
# literal (rows 8-12) are not integer constant expressions, and an address
# constant cast to an integer type (rows 13-16) is not a static initializer.
# Entries are row:line:message; the line is asserted (case labels, rows 5 and
# 11, carry no location) and each row also fails if a second error is
# reported. Controls: the conforming spellings, with their values.
set(_sce_ice "_Static_assert requires an integer constant expression")
set(_sce_fvm "variably-modified type not allowed at file scope")
set(_sce_enum "enumerator value must be an integer constant expression")
set(_sce_case "case label requires an integer constant expression")
set(_sce_init "initializer element is not a compile-time constant")
set(_sce_rows
    "1:21:${_sce_ice}" "2:23:${_sce_fvm}" "3:25:${_sce_enum}"
    "4:27:bit-field width is not an integer constant expression"
    "5::${_sce_case}" "6:31:variable length array cannot have static or thread storage duration"
    "7:33:${_sce_ice}" "8:35:${_sce_ice}" "9:37:${_sce_fvm}" "10:39:${_sce_enum}"
    "11::${_sce_case}" "12:43:${_sce_init}" "13:45:${_sce_init}"
    "14:47:${_sce_init}" "15:49:${_sce_init}" "16:51:${_sce_init}")
foreach(entry IN LISTS _sce_rows)
    string(REGEX MATCH "^([0-9]+):([0-9]*):(.*)$" _m "${entry}")
    set(row ${CMAKE_MATCH_1})
    set(line ${CMAKE_MATCH_2})
    set(msg ${CMAKE_MATCH_3})
    if(line)
        set(_re "6\\.6_strict_constant_expressions\\.c:${line}:[0-9]+: error: ${msg}")
    else()
        set(_re "error: ${msg}")
    endif()
    add_test(
        NAME std-lang-6.6-07-strict-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_strict_constant_expressions.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.6-07-strict-${row}.wasm
    )
    set_tests_properties(std-lang-6.6-07-strict-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_re}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.6-07-strict-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_strict_constant_expression_controls.c)
# #255: at file scope, `sizeof expr` is an integer constant expression in an
# array bound and an enumerator value; `sizeof(type)` controls; a real VLA and
# a non-constant enumerator value stay errors (one error per row, located).
add_standard_run_test(lang-6.6-09-file-scope-sizeof ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_file_scope_sizeof_expr.c)
add_standard_run_test(lang-6.6-09-file-scope-sizeof-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_file_scope_sizeof_controls.c)
foreach(entry IN ITEMS "1:11:6:${_sce_fvm}" "2:13:14:${_sce_fvm}" "3:15:12:${_sce_enum}")
    string(REGEX MATCH "^([0-9]+):([0-9]+):([0-9]+):(.*)$" _m "${entry}")
    set(row ${CMAKE_MATCH_1})
    add_test(
        NAME std-lang-6.6-09-file-scope-vla-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_file_scope_vla.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.6-09-file-scope-vla-${row}.wasm
    )
    set_tests_properties(std-lang-6.6-09-file-scope-vla-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.6_file_scope_vla\\.c:${CMAKE_MATCH_2}:${CMAKE_MATCH_3}: error: ${CMAKE_MATCH_4}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #265: the address of a _Thread_local object (directly, through `.` and
# `[ ]`, a _Thread_local array's decay) is not an address constant (6.6p9,
# 6.2.4p4) in a file-scope initializer (6.7.9p4). Entries are row:line:column
# at host cc's position; each row also fails if a second error is reported.
# Controls: the same forms on objects of static storage duration.
foreach(entry "1:15:10" "2:17:10" "3:19:10" "4:21:10" "5:23:13" "6:25:11" "7:27:19" "8:29:26"
              "9:31:10" "10:33:24" "11:35:10" "12:37:10")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    add_test(
        NAME std-lang-6.6-06-thread-local-address-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_thread_local_address_constant.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.6-06-thread-local-address-${row}.wasm
    )
    set_tests_properties(std-lang-6.6-06-thread-local-address-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.6_thread_local_address_constant\\.c:${line}:${col}: error: initializer element is not a compile-time constant"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.6-06-thread-local-address-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_thread_local_address_constant_controls.c)

# #167: case/default labels nested inside statements of the switch body
# (Duff's device; inner block, if, for, while, do bodies). Backs catalog row
# LANG-6.8.4.2-01 alongside the generated std-lang-6.8.4.2-01.
add_standard_run_test(lang-6.8.4.2-01-nested ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.4.2_case_in_nested_statement.c)

# #168: run-time values of u/U/L character constants and string literals, and
# octal/hex escapes in unprefixed/u8 literals as single bytes. Back catalog rows
# LANG-6.4.4.4-01/-05 and LANG-6.4.5-01 alongside their unit-test xrefs.
add_standard_run_test(lang-6.4.5-01-wide-values ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.5_wide_literal_values.c)
add_standard_run_test(lang-6.4.5-01-narrow-escapes ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.5_narrow_escape_bytes.c)

# #292: 6.4.4 constants and 6.4.5 string literals — the type of an unsuffixed
# integer constant, float-constant rounding, the type of an enumeration
# constant and of a character constant, the packed value of a multi-character
# constant (in every context and in #if), and a string literal initializing a
# static array.
add_standard_static_assert(lang-6.4.4.1-02 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.1_integer_constant_type.c)
add_standard_run_test(lang-6.4.4.2-02 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.2_floating_constant_rounding.c)
add_standard_static_assert(lang-6.4.4.3-01 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.3_enumeration_constant_type.c)
add_standard_static_assert(lang-6.4.4.4-02 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.4_char_constant_type.c)
add_standard_run_test(lang-6.4.4.4-03 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.4_multichar_constant_value.c)
add_standard_run_test(lang-6.4.5-04 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.5_static_array_terminator.c)

# #205: the linker sizes the stack for a frame that uses the _Alignas realign
# prologue (a 200000-byte over-aligned local, larger than the default reserve).
add_standard_run_test(lang-6.7.5-01-large-frame ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.5_alignas_large_automatic.c)

# #169: _Alignas honoured at run time (member layout, sizeof/_Alignof/offsetof
# in executed code, static and automatic object addresses; single TU). Backs
# catalog rows LANG-6.7.5-01, LANG-6.2.8-03 and LANG-6.2.8-04.
add_standard_run_test(lang-6.7.5-01-runtime ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.5_alignas_runtime_layout.c)

# #180: block-scope objects of fundamental alignment sit at aligned addresses at
# every call depth (the frame pointer itself is aligned). Backs catalog rows
# LANG-6.2.8-01 and LANG-6.2.8-02.
add_standard_run_test(lang-6.2.8-01-automatic ${CMAKE_CURRENT_SOURCE_DIR}/language/6.2_concepts/6.2.8_automatic_natural_alignment.c)

# §7.13 <setjmp.h> — nonlocal jumps (#133). Hand-written rather than generated:
# the catalog carried these as `deferred`, and they move to `supported` with
# this batch. They link libc, since the tag longjmp throws is defined there.
add_standard_run_test(libc-setjmp-jmp_buf ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/jmp_buf_type.c)
add_standard_run_test(libc-setjmp-setjmp ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/setjmp_basic.c)
add_standard_run_test(libc-setjmp-longjmp ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/longjmp_zero.c)
add_standard_run_test(libc-setjmp-longjmp-nested ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/longjmp_nested.c)
add_standard_run_test(libc-setjmp-longjmp-live-vla ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/longjmp_live_vla.c)
# #181: control comes back to the setjmp site after longjmp.
add_standard_run_test(libc-setjmp-longjmp-resume ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/longjmp_resume_contexts.c)
# #199: a longjmp to a setjmp in a do or for condition resumes at the condition.
add_standard_run_test(libc-setjmp-loop-condition ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/longjmp_loop_condition.c)
# #201: `continue` in a do body evaluates the controlling expression next
# (6.8.6.2p2); row R4 combines it with a setjmp condition (#199).
add_standard_run_test(lang-6.8.6.2-01-do-while ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.2_continue_do_while.c)
# #181: a void function that calls setjmp returns at its closing brace. Before
# the fix it looped forever; the short timeout makes that a failure, not a stall.
add_standard_run_test(libc-setjmp-void-falloff ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/setjmp_void_falloff.c)
if(TEST std-libc-setjmp-void-falloff)
    set_tests_properties(std-libc-setjmp-void-falloff PROPERTIES TIMEOUT 5)
endif()
# #203: the input ends before a closing brace (compound statement, struct,
# enum, initializer list). Each test passes only on "expected '}'" at the
# file:line:column host cc reports: on the final newline when the file ends
# with one. Entries are name:file:line:column.
foreach(entry
        "compound:6.8_statements/6.8.2_eof_in_compound_statement.c:3:26"
        "nested-block:6.8_statements/6.8.2_eof_in_nested_block.c:3:35"
        "second-function:6.8_statements/6.8.2_eof_in_second_function.c:5:13"
        "blank-line:6.8_statements/6.8.2_eof_after_blank_line.c:4:1"
        "struct:6.7_declarations/6.7.2.1_eof_in_struct_body.c:3:18"
        "enum:6.7_declarations/6.7.2.2_eof_in_enum_body.c:3:14"
        "initializer:6.7_declarations/6.7.9_eof_in_initializer_list.c:3:17")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 name)
    list(GET _parts 1 file)
    list(GET _parts 2 line)
    list(GET _parts 3 col)
    get_filename_component(base "${file}" NAME)
    string(REPLACE "." "\\." base_rx "${base}")
    add_test(
        NAME std-lang-6.8.2-02-eof-${name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/${file}
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.8.2-02-eof-${name}.o
    )
    set_tests_properties(std-lang-6.8.2-02-eof-${name} PROPERTIES
        PASS_REGULAR_EXPRESSION "${base_rx}:${line}:${col}: error: expected '}'"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #217: `( )` and `[ ]` occur in pairs (6.4.6p3). A missing `)` or `]` is
# rejected at the next token (mid-file rows, -DROW=n) or at the end of input
# (one file each), at the file:line:column host cc reports. Entries are
# name:row-or-0:file:line:column:closer. The control file compiles.
foreach(entry
        "mid-1:1:6.4.6_unpaired_mid_file.c:7:24:)"
        "mid-2:2:6.4.6_unpaired_mid_file.c:9:8:]"
        "mid-3:3:6.4.6_unpaired_mid_file.c:11:41:]"
        "mid-4:4:6.4.6_unpaired_mid_file.c:13:12:)"
        "mid-5:5:6.4.6_unpaired_mid_file.c:15:21:)"
        "mid-6:6:6.4.6_unpaired_mid_file.c:17:25:)"
        "mid-7:7:6.4.6_unpaired_mid_file.c:19:29:)"
        "eof-paren-expr:0:6.4.6_eof_paren_expr.c:3:26:)"
        "eof-array-size:0:6.4.6_eof_array_size.c:3:8:]"
        "eof-parameter-list:0:6.4.6_eof_parameter_list.c:3:12:)"
        "eof-subscript:0:6.4.6_eof_subscript.c:3:37:]"
        "eof-paren-initializer:0:6.4.6_eof_paren_initializer.c:3:11:)"
        "eof-array-size-no-semicolon:0:6.4.6_eof_array_size_no_semicolon.c:3:8:]"
        "eof-paren-no-newline:0:6.4.6_eof_paren_no_newline.c:3:11:)"
        "eof-bracket-no-newline:0:6.4.6_eof_bracket_no_newline.c:3:8:]"
        "eof-atomic-type:0:6.4.6_eof_atomic_type.c:3:12:)"
        "eof-alignas:0:6.4.6_eof_alignas.c:3:11:)")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 name)
    list(GET _parts 1 row)
    list(GET _parts 2 file)
    list(GET _parts 3 line)
    list(GET _parts 4 col)
    list(GET _parts 5 closer)
    string(REPLACE "." "\\." base_rx "${file}")
    set(_rowdef "")
    if(NOT row STREQUAL "0")
        set(_rowdef "-DROW=${row}")
    endif()
    add_test(
        NAME std-lang-6.4.6-03-${name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} ${_rowdef}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/${file}
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.4.6-03-${name}.o
    )
    set_tests_properties(std-lang-6.4.6-03-${name} PROPERTIES
        PASS_REGULAR_EXPRESSION "${base_rx}:${line}:${col}: error: expected '\\${closer}'"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.4.6-03-paired
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
            -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.6_paired_paren_bracket.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.4.6-03-paired.o
)
set_tests_properties(std-lang-6.4.6-03-paired PROPERTIES
    LABELS "standard;status-supported" TIMEOUT 30)
# #187: the contexts 7.13.1.1p4 permits still compile and resume; every other
# context is rejected. The rejection rows are compiled hosted (-c, no
# -ffreestanding), because -ffreestanding rejects every setjmp for a different
# reason, and pass only when wvmcc gives the setjmp-context diagnostic.
# #204: rows 11-13 put setjmp in a for clause-1 (expression, declaration, cast
# to void; row 13 needs #210 to parse).
add_standard_run_test(libc-setjmp-p4-contexts ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/setjmp_p4_contexts.c)
foreach(row RANGE 1 13)
    add_test(
        NAME std-libc-setjmp-outside-p4-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/libc/setjmp/setjmp_outside_p4.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/libc-setjmp-outside-p4-${row}.o
    )
    set_tests_properties(std-libc-setjmp-outside-p4-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "setjmp cannot be used here"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()

# #192: a diagnostic on a token from a macro expansion names the file and line
# where the macro is used. Each row compiles hosted (-c) and passes only when the
# diagnostic is at the expected file:line:column (rows 1, 3-6 match host clang's
# primary location; row 2 is the <setjmp.h> repro, which clang accepts).
foreach(case "1:22:13" "2:24:13" "3:26:13" "4:28:13" "5:30:23" "6:32:13")
    string(REPLACE ":" ";" _parts "${case}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    add_test(
        NAME std-lang-6.10.3-macro-diag-location-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.3_macro_diagnostic_location.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.10.3-macro-diag-location-${row}.o
    )
    set_tests_properties(std-lang-6.10.3-macro-diag-location-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.10\\.3_macro_diagnostic_location\\.c:${line}:${col}: error"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()

# #291: #pragma STDC FENV_ACCESS / CX_LIMITED_RANGE in every state, as a
# directive and through _Pragma, compile without a diagnostic and the program
# runs. The controls keep FP_CONTRACT accepted silently.
set(_sp ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.6_stdc_pragmas)
set(_so ${CMAKE_CURRENT_BINARY_DIR}/lang-6.10.6-03-stdc-pragmas)
if(WASMVM_EXECUTABLE)
    foreach(_v "" "_controls")
        string(REPLACE "_" "-" _n "${_v}")
        add_test(
            NAME std-lang-6.10.6-03-stdc-pragmas${_n}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${_sp}${_v}.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_so}${_n}.wasm' 2>&1 && '${WASMVM_EXECUTABLE}' '${_so}${_n}.wasm' && echo stdc-pragmas-ran"
        )
        set_tests_properties(std-lang-6.10.6-03-stdc-pragmas${_n} PROPERTIES
            PASS_REGULAR_EXPRESSION "stdc-pragmas-ran"
            FAIL_REGULAR_EXPRESSION "warning:|error:"
            LABELS "standard;run;status-supported" TIMEOUT 30)
    endforeach()
endif()

# #182: in a block-scope initializer, an undesignated value after a nested
# designator continues inside the designated member or element (6.7.9p17).
add_standard_run_test(lang-6.7.9-11-block-nested-continuation ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_nested_designator_continuation.c)
# #207: in a block-scope initializer or a compound literal, a designator naming
# an aggregate member followed by non-braced values fills that member and
# continues after it. Before #207 wvmcc did not terminate on these, so each
# form is its own test with a 20 s limit. The controls compiled before #207.
# file_scope is the same form at file scope, accepted since #194.
foreach(form one two three array compound_literal controls file_scope)
    string(REPLACE "_" "-" _tn "${form}")
    add_standard_run_test(lang-6.7.9-11-designator-aggregate-scalar-${_tn}
        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_aggregate_scalar_${form}.c)
    if(TEST std-lang-6.7.9-11-designator-aggregate-scalar-${_tn})
        set_tests_properties(std-lang-6.7.9-11-designator-aggregate-scalar-${_tn} PROPERTIES TIMEOUT 20)
    endif()
endforeach()
# #207: the same with an empty struct, which has no subobject to take the
# value. Since #218 an empty struct is itself an error (6.7.2.1p1), reported at
# its keyword, which ends compilation before the initializer is checked.
foreach(entry
        "member:6.7.9_designator_empty_struct_member.c:4:1"
        "element:6.7.9_designator_empty_struct_element.c:4:1")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 name)
    list(GET _parts 1 file)
    list(GET _parts 2 line)
    list(GET _parts 3 col)
    string(REPLACE "." "\\." file_rx "${file}")
    add_test(
        NAME std-lang-6.7.9-11-designator-empty-struct-${name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/${file}
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-designator-empty-struct-${name}.o
    )
    set_tests_properties(std-lang-6.7.9-11-designator-empty-struct-${name} PROPERTIES
        PASS_REGULAR_EXPRESSION "${file_rx}:${line}:${col}: error: struct with no members"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 20)
endforeach()
# #197: an anonymous struct/union member takes one position in an
# initializer, and a designator may name a member inside it (6.7.2.1p13).
add_standard_run_test(lang-6.7.2.1-09-anonymous-init-block ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_anonymous_member_init_block.c)
add_standard_run_test(lang-6.7.2.1-09-anonymous-init-static ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_anonymous_member_init_static.c)
# #197: brace elision into an anonymous member, and values after a designator
# for a member inside it, at file scope and block scope (6.7.9p17, p20).
add_standard_run_test(lang-6.7.2.1-09-anonymous-init-elision ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_anonymous_member_init_elision.c)
# #197: the internal designator that names an anonymous member after the
# rewrite never shows in any output. Rows 1-2 must compile; row 3 must report
# its excess value.
foreach(row RANGE 1 3)
    add_test(
        NAME std-lang-6.7.2.1-09-anonymous-init-internal-name-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_anonymous_member_init_internal_name.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.1-09-anonymous-init-internal-name-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.2.1-09-anonymous-init-internal-name-${row} PROPERTIES
        FAIL_REGULAR_EXPRESSION "#anon"
        LABELS "standard;status-supported" TIMEOUT 30)
endforeach()
set_tests_properties(std-lang-6.7.2.1-09-anonymous-init-internal-name-3 PROPERTIES
    PASS_REGULAR_EXPRESSION "excess elements in initializer"
    LABELS "standard;compile-fail;status-supported")
# #245: an automatic char/short initialized with a value out of its range
# gets the converted value (6.7.9p11, 6.3.1.3).
add_standard_run_test(lang-6.7.9-01-narrow-local-initialization ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_narrow_local_initialization.c)
# #286: an automatic scalar whose address is taken gets the value of its
# braced initializer (6.7.9p11), converted to its type.
add_standard_run_test(lang-6.7.9-01-braced-scalar-address-taken ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_braced_scalar_address_taken.c)
add_standard_run_test(lang-6.7.9-01-braced-scalar-address-taken-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_braced_scalar_address_taken_controls.c)
# #288: a character array member or element initialized by a string literal,
# with or without braces, gets the string's characters (6.7.9p14, p15).
add_standard_run_test(lang-6.7.9-09-member-braced-string ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_member_braced_string.c)
add_standard_run_test(lang-6.7.9-09-member-braced-string-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_member_braced_string_controls.c)
# #249: an argument to a char/short parameter is converted to the parameter's
# type (6.5.2.2p7): direct calls, calls through a pointer, variadic functions.
add_standard_run_test(lang-6.5.2.2-03-narrow-argument ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.2_narrow_argument_conversion.c)
# #296: a call through a cast to a pointer to function.
add_standard_run_test(lang-6.5.2.2-call-through-cast ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.2_call_through_cast.c)
# #324: constraint violations that reached codegen (or gave a parse error),
# each in an unused static function so the default passes would drop it.
# Entries are name:row:line:column:message; each row fails on a second error.
set(_r1 "use of undeclared identifier 'undecl_n'")
set(_r2 "called object is not a function or function pointer")
set(_g1 "invalid application of '_Alignof' to")
foreach(entry IN ITEMS
        "lang-6.5.1-02-undeclared-vla-bound:1:12:28:${_r1}"
        "lang-6.5.1-02-undeclared-sizeof-vla-bound:2:14:41:${_r1}"
        "lang-6.5.1-02-undeclared-typedef-vla-bound:3:16:36:${_r1}"
        "lang-6.5.2.2-01-call-void-pointer:4:18:33:${_r2}"
        "lang-6.5.2.2-01-call-int-pointer:5:20:31:${_r2}"
        "lang-6.5.2.2-01-call-void-object:6:22:34:${_r2}"
        "lang-6.5.3.4-01-alignof-function:7:24:30:${_g1} a function type"
        "lang-6.5.3.4-01-alignof-function-typedef:8:27:30:${_g1} a function type"
        "lang-6.5.3.4-01-alignof-void:9:29:30:${_g1} an incomplete type 'void'"
        "lang-6.5.3.4-01-alignof-incomplete-struct:10:32:30:${_g1} an incomplete type 'struct X'"
        "lang-6.5.3.4-01-alignof-incomplete-array:11:34:30:${_g1} an incomplete type 'int\\[\\]'")
    string(REGEX MATCH "^([^:]+):([0-9]+):([0-9]+):([0-9]+):(.*)$" _m "${entry}")
    set(_name ${CMAKE_MATCH_1})
    add_test(
        NAME std-${_name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${CMAKE_MATCH_2}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5_codegen_reached_constraints.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/${_name}.o
    )
    set_tests_properties(std-${_name} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5_codegen_reached_constraints\\.c:${CMAKE_MATCH_3}:${CMAKE_MATCH_4}: error: ${CMAKE_MATCH_5}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #274: an array a block-scope extern declaration names, defined later in the
# TU, in pointer arithmetic: `*(ea + 1)`, `*(ea + 2 - 1)` (rows R1 and R3,
# 6.5.6p8); rows C1-C8 are controls. `n + arr` is lang-6.5.6-05-int-plus-array.
add_standard_run_test(lang-6.5.6-04-block-extern-array ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.6_block_extern_array.c)
# #284: an integer plus an array, `*(n + arr)`, for a local, a file-scope and a
# block-scope extern array (6.3.2.1p3, 6.5.6p8); the controls keep `arr + n`,
# `arr - n` and `ptr + n`.
add_standard_run_test(lang-6.5.6-05-int-plus-array ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.6_int_plus_array.c)
add_standard_run_test(lang-6.5.6-05-int-plus-array-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.6_int_plus_array_controls.c)
# #274: the type a block-scope extern declaration records ends with its block
# (6.2.1p4): `ea`, declared by an extern in f, is not in scope in g. This row
# only checks that an error is reported, not its message or position: wvmcc
# reports "indirection requires a pointer operand", not host cc's
# "use of undeclared identifier 'ea'".
add_test(
    NAME std-lang-6.2.1-03-block-extern-not-visible-after
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.2_concepts/6.2.1_block_extern_not_visible_after.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.2.1-03-block-extern-not-visible-after.wasm
)
set_tests_properties(std-lang-6.2.1-03-block-extern-not-visible-after PROPERTIES
    PASS_REGULAR_EXPRESSION "error:"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #233: an implicit conversion of a scalar to _Bool gives 0 or 1 from the
# value itself (6.3.1.2p1): initialization, assignment, argument, return, ...
add_standard_run_test(lang-6.3.1.2-01-implicit-conversion ${CMAKE_CURRENT_SOURCE_DIR}/language/6.3_conversions/6.3.1.2_bool_implicit_conversion.c)
# #231: a block-scope static initialized at run time converts the value to
# the object's type (6.7.9p11), once.
add_standard_run_test(lang-6.7.9-01-static-runtime-conversion ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_runtime_conversion.c)
# #244: an integer constant expression of type unsigned int is computed modulo
# 2^32 in the type the usual arithmetic conversions give (6.3.1.3p2, 6.3.1.8).
add_standard_run_test(lang-6.6-01-unsigned-int-width ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_unsigned_int_constant_width.c)
# #243: a static or file-scope _Bool initialized at compile time gets 0 or 1
# (6.3.1.2p1), also from a wide integer or an address constant.
add_standard_run_test2(lang-6.3.1.2-01-static-initializer
    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.3_conversions/6.3.1.2_bool_static_initializer.c
    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.3_conversions/6.3.1.2_bool_static_initializer_defs.c)
# #250: in an address constant `(T *)obj + n` the offset is n * sizeof(T)
# (6.5.6p8), also for an object another TU defines.
add_standard_run_test2(lang-6.6-06-cast-scale
    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_address_constant_cast_scale.c
    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_address_constant_cast_scale_defs.c)
# #253: the same for a cast to a typedef name for a pointer type, in an
# address constant and at run time; a pointer into another memory keeps its
# value through such a cast.
add_standard_run_test(lang-6.6-06-typedef-cast-scale
    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.6_constant_expressions/6.6_address_constant_typedef_cast_scale.c)
# #196: a designated member of a union, in a file-scope initializer, is the
# member initialized (6.7.9p7).
add_standard_run_test(lang-6.7.9-11-static-union-designator ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_union_designator.c)
# #196: an unknown member named in a union initializer is still an error; the
# test passes only on that diagnostic.
add_test(
    NAME std-lang-6.7.9-11-static-union-unknown-member
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_union_unknown_member.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-static-union-unknown-member.wasm
)
set_tests_properties(std-lang-6.7.9-11-static-union-unknown-member PROPERTIES
    PASS_REGULAR_EXPRESSION "designator refers to unknown member 'zz'"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #200: a union initializer with several clauses, at file scope: each clause
# initializes the union in turn and a later one overrides an earlier one
# (6.7.9p17-p19); a value with no member left is an error (6.7.9p2).
add_standard_run_test(lang-6.7.9-11-static-union-several-clauses ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_union_several_clauses.c)
foreach(row RANGE 1 3)
    add_test(
        NAME std-lang-6.7.9-11-static-union-excess-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_union_excess.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-static-union-excess-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-static-union-excess-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "excess elements in initializer"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #262: `.` and `->` on a member whose type is a typedef'd struct or union
# (6.5.2.3p3,p4). Each row compiles, links and runs, and passes when it exits
# 0 (its value equals host cc's). The controls are forms that already worked.
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 13)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.2.3-01-typedef-member-${row}.wasm)
        add_test(
            NAME std-lang-6.5.2.3-01-typedef-member-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.3_typedef_member_access.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.5.2.3-01-typedef-member-${row} PROPERTIES
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
add_standard_run_test(lang-6.5.2.3-01-typedef-member-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.3_typedef_member_access_controls.c)
# #216: at block scope, a value with no object left to initialize (past the
# end of an array, past a struct's last member, after a union's first clause)
# is an error (6.7.9p2). Rows 1-6 pass only on the error at the value's line
# and column; row 7, at file scope, fails if the error is reported twice.
add_standard_run_test(lang-6.7.9-11-block-excess-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_excess_controls.c)
set(_block_excess_pos "13:35" "15:40" "17:38" "19:39" "21:37" "23:42")
foreach(row RANGE 1 7)
    add_test(
        NAME std-lang-6.7.9-11-block-excess-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_excess.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-block-excess-${row}.wasm
    )
    if(row LESS 7)
        math(EXPR _idx "${row} - 1")
        list(GET _block_excess_pos ${_idx} _pos)
        set_tests_properties(std-lang-6.7.9-11-block-excess-${row} PROPERTIES
            PASS_REGULAR_EXPRESSION "block_excess\\.c:${_pos}: error: excess elements in initializer"
            LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    else()
        set_tests_properties(std-lang-6.7.9-11-block-excess-${row} PROPERTIES
            PASS_REGULAR_EXPRESSION "excess elements in initializer"
            FAIL_REGULAR_EXPRESSION "excess elements in initializer.*excess elements in initializer"
            LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    endif()
endforeach()
# #237: a block-scope scalar, automatic or static, whose braced initializer
# has more than one value is an error at the first excess value (6.7.9p2,
# p11), with the file-scope message. Each row passes only on its error at host
# cc's line and column and fails if a second error is reported; row 7, a
# block-scope extern, keeps its one 6.7.9p5 error.
add_standard_run_test(lang-6.7.9-02-block-scalar-excess-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_scalar_excess_controls.c)
set(_block_scalar_excess_pos
    "11:18: error: too many initializers for scalar"
    "13:25: error: too many initializers for scalar"
    "15:18: error: too many initializers for scalar"
    "17:24: error: too many initializers for scalar"
    "19:19: error: too many initializers for scalar"
    "21:26: error: too many initializers for scalar"
    "23:16: error: declaration at block scope with external linkage shall not have an initializer"
    "25:16: error: too many initializers for scalar")
foreach(row RANGE 1 8)
    math(EXPR _idx "${row} - 1")
    list(GET _block_scalar_excess_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.9-02-block-scalar-excess-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_scalar_excess.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-02-block-scalar-excess-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-02-block-scalar-excess-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "block_scalar_excess\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #287: a scalar initializer in a second pair of braces (6.7.9p11) is an error
# at the inner `{` at every storage class, automatic (address taken or not),
# block static and file scope, a pointer too; and a declared scalar's empty
# braces (6.7.9p1, LANG-6.7.9-16) are an error at the `{`. Each row passes
# only on its one error at host cc's -pedantic warning position; an
# empty-braces row also fails on the "cannot be encoded" warning file scope
# used to give.
add_standard_run_test(lang-6.7.9-01-scalar-brace-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_scalar_brace_controls.c)
set(_scalar_nested_braces_pos "11:25" "13:25" "15:32" "17:12" "20:26")
set(_scalar_empty_braces_pos "9:23" "11:23" "13:30" "15:9" "18:10")
foreach(row RANGE 1 5)
    math(EXPR _idx "${row} - 1")
    list(GET _scalar_nested_braces_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-01-scalar-nested-braces-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_scalar_nested_braces.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-01-scalar-nested-braces-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-01-scalar-nested-braces-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "scalar_nested_braces\\.c:${_pos}: error: invalid initializer for scalar"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    list(GET _scalar_empty_braces_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-16-scalar-empty-braces-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_scalar_empty_braces.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-16-scalar-empty-braces-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-16-scalar-empty-braces-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "scalar_empty_braces\\.c:${_pos}: error: empty initializer braces are not allowed before C23"
        FAIL_REGULAR_EXPRESSION "error:.*error:;cannot be encoded"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #242: in a file-scope initializer, a value left over in the braced list for
# a member (struct, union, array or scalar, reached by a designator, a
# designator list or by position, including a typedef-named or const member)
# is an error at that value (6.7.9p2). Each row passes only on its error at
# host cc's line and column and fails if a second error is reported.
add_standard_run_test(lang-6.7.9-11-static-designated-member-excess-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_designated_member_excess_controls.c)
set(_static_designated_member_excess_pos
    "20:39: error: excess elements in initializer"
    "22:34: error: excess elements in initializer"
    "24:37: error: excess elements in initializer"
    "26:42: error: excess elements in initializer"
    "28:47: error: excess elements in initializer"
    "30:41: error: excess elements in initializer"
    "32:42: error: excess elements in initializer"
    "34:53: error: excess elements in initializer"
    "36:42: error: excess elements in initializer"
    "38:40: error: excess elements in initializer"
    "40:34: error: too many initializers for scalar"
    "42:39: error: excess elements in initializer"
    "44:49: error: excess elements in initializer"
    "46:32: error: excess elements in initializer"
    "48:39: error: excess elements in initializer"
    "50:39: error: excess elements in initializer"
    "52:32: error: excess elements in initializer"
    "54:38: error: excess elements in initializer")
foreach(row RANGE 1 18)
    math(EXPR _idx "${row} - 1")
    list(GET _static_designated_member_excess_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.9-11-static-designated-member-excess-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_designated_member_excess.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-static-designated-member-excess-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-static-designated-member-excess-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "static_designated_member_excess\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #183: in a file-scope initializer, an undesignated value after a nested
# designator continues inside the designated member or element (6.7.9p17).
add_standard_run_test(lang-6.7.9-11-static-nested-then-positional ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_nested_designator_then_positional.c)
# #194: in a file-scope initializer, an undesignated value after a designated
# member initializes the member that follows it (6.7.9p17); a value past the
# last member is still an error (6.7.9p2).
add_standard_run_test(lang-6.7.9-11-static-designated-then-positional ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_designated_then_positional.c)
add_standard_run_test(lang-6.7.9-11-static-array-designator-then-positional ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_array_designator_then_positional.c)
add_test(
    NAME std-lang-6.7.9-11-static-designated-then-positional-excess
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_designated_then_positional_excess.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-static-designated-then-positional-excess.wasm
)
set_tests_properties(std-lang-6.7.9-11-static-designated-then-positional-excess PROPERTIES
    PASS_REGULAR_EXPRESSION "excess elements in initializer"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #225: in a file-scope initializer, clauses are placed by position, not
# counted: several designated clauses may initialize one member or element
# (6.7.9p17-p19), and an undesignated value past the last element is excess
# (6.7.9p2), here after `[1]` in an int[2].
add_standard_run_test(lang-6.7.9-11-static-designated-twice ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_designated_twice.c)
add_test(
    NAME std-lang-6.7.9-11-static-array-designated-excess
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_array_designated_excess.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-static-array-designated-excess.wasm
)
set_tests_properties(std-lang-6.7.9-11-static-array-designated-excess PROPERTIES
    PASS_REGULAR_EXPRESSION "designated_excess\\.c:7:30: error: excess elements in initializer"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #184: an index designator past the end of its array is diagnosed at the
# index, wherever it sits in a designator list and at either scope (6.7.9p6);
# in-range ones still place their values. Each row's regex names the line and
# column of its index.
add_standard_run_test(lang-6.7.9-11-designator-index-in-range ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_index_in_range.c)
set(_index_range_pos "11:28" "13:38" "15:45" "17:32" "19:34" "21:38" "23:41")
foreach(row RANGE 1 7)
    math(EXPR _idx "${row} - 1")
    list(GET _index_range_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-11-designator-index-out-of-range-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_index_out_of_range.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-designator-index-out-of-range-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-designator-index-out-of-range-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "out_of_range\\.c:${_pos}: error: designator index out of range"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #195, #214: a designator whose kind does not fit the current object ([n] on
# a non-array, .m on a non-struct/union) is diagnosed at the designator, at
# either scope (6.7.9p6, p7). Each row's regex names its line and column; the
# run test holds the controls.
add_standard_run_test(lang-6.7.9-11-designator-kind-match ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_kind_match.c)
set(_kind_mismatch_pos "12:23" "14:33" "16:25" "18:35" "20:25" "22:35" "24:27")
set(_kind_mismatch_msg "index" "index" "index" "index" "member" "member" "member")
foreach(row RANGE 1 7)
    math(EXPR _idx "${row} - 1")
    list(GET _kind_mismatch_pos ${_idx} _pos)
    list(GET _kind_mismatch_msg ${_idx} _msg)
    if(_msg STREQUAL "index")
        set(_regex "kind_mismatch\\.c:${_pos}: error: index designator applied to non-array type")
    else()
        set(_regex "kind_mismatch\\.c:${_pos}: error: member designator applied to non-struct/union type")
    endif()
    add_test(
        NAME std-lang-6.7.9-11-designator-kind-mismatch-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_kind_mismatch.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-designator-kind-mismatch-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-designator-kind-mismatch-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_regex}"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #209: a member designator naming no member of the current object is
# diagnosed at the member name, at either scope, in a chain or in nested
# braces (6.7.9p7). Each row passes only on its error at host cc's line and
# column, and fails if it is reported twice. The run test holds the controls.
add_standard_run_test(lang-6.7.9-11-designator-known-member ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_known_member.c)
set(_unknown_member_pos "12:25" "14:38" "16:32" "18:31" "20:35" "22:42" "24:37" "26:44" "28:42" "30:49" "32:33")
foreach(row RANGE 1 11)
    math(EXPR _idx "${row} - 1")
    list(GET _unknown_member_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-11-designator-unknown-member-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_unknown_member.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-designator-unknown-member-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-designator-unknown-member-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "unknown_member\\.c:${_pos}: error: designator refers to unknown member 'zz'"
        FAIL_REGULAR_EXPRESSION "unknown member 'zz'.*unknown member 'zz'"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #226: a compound literal's initializer has the designator constraints of a
# declaration's (6.5.2.5p3, 6.7.9p6-p7): unknown member (rows 1-5), designator
# kind (6-7), index range (8) and sign (9). Each row passes only on its error at
# host cc's line and column, and fails if it is reported twice.
add_standard_run_test(lang-6.7.9-11-compound-literal-designator-ok ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.5.2.5_compound_literal_designator_ok.c)
# #232: the unsized row is a run test now that the literal's size follows its
# designators (six elements, element 5 set).
add_standard_run_test(lang-6.7.9-11-compound-literal-designator-unsized ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.5.2.5_compound_literal_designator_unsized.c)
# #232: a compound literal of an array of unknown size is completed from its
# initializer as a declaration's is (6.7.9p22): designators, brace elision and a
# braced string literal, at block and file scope.
add_standard_run_test(lang-6.5.2.5-01-unknown-size ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_unknown_size.c)
# #247: a file-scope compound literal (static storage, 6.5.2.5p5) is initialized
# with brace elision as a declaration is (6.7.9p20): array of struct, struct
# with an array, nested, unknown size, a literal in a literal; controls: the
# fully braced literals and the equivalent declarations.
add_standard_run_test(lang-6.7.9-10-compound-literal-static-elision ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_static_elision.c)
# #236: a compound literal of a typedef-name type has the typedef's type (an
# array of unknown size, a complete array, a struct), at block and file scope.
add_standard_run_test(lang-6.5.2.5-01-typedef ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_typedef.c)
# #257: the same as the operand of prefix ++/--: a member or element of a
# typedef'd struct, union, array or pointer compound literal (rows 1-8);
# rows 9-14 are controls.
add_standard_run_test(lang-6.5.2.5-01-typedef-incdec ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_typedef_incdec.c)
# #261: ++/-- on an element of a compound literal whose type name has an
# abstract declarator ((int[3]), (int *)) or begins with a qualifier
# (rows T1-T6); rows K1-K7 are controls.
add_standard_run_test(lang-6.5.2.5-01-abstract-incdec ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_abstract_incdec.c)
set(_cl_designator_pos "11:48" "13:47" "15:52" "17:53" "19:39" "21:47" "23:45" "25:38" "27:38")
set(_cl_designator_msg
    "designator refers to unknown member 'zz'" "designator refers to unknown member 'zz'"
    "designator refers to unknown member 'zz'" "designator refers to unknown member 'zz'"
    "designator refers to unknown member 'zz'" "index designator applied to non-array type"
    "member designator applied to non-struct/union type" "designator index out of range"
    "designator index is negative")
foreach(row RANGE 1 9)
    math(EXPR _idx "${row} - 1")
    list(GET _cl_designator_pos ${_idx} _pos)
    list(GET _cl_designator_msg ${_idx} _msg)
    add_test(
        NAME std-lang-6.7.9-11-compound-literal-designator-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.5.2.5_compound_literal_designator.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-compound-literal-designator-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-compound-literal-designator-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "compound_literal_designator\\.c:${_pos}: error: ${_msg}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #213: a file-scope initializer's diagnostics are at host cc's line and
# column and reported once (6.7.9p2, p11, p16): rows 1-2 a struct's excess value
# (reported by the top-level position check, #225), row 3 one inside a nested
# member (reported by the recursive check), 4 a union's, 5 an array's, 6 a
# scalar's second value, 7 a struct from a scalar, 8 a scalar in nested braces,
# 9-10 a union's after a designator (reported by the union check only).
# Each passes only on its error at the value's line and column (the
# declarator's for row 7) and fails if a second error is reported.
set(_static_init_loc_pos
    "12:33: error: excess elements in initializer"
    "14:35: error: excess elements in initializer"
    "16:33: error: excess elements in initializer"
    "18:25: error: excess elements in initializer"
    "20:27: error: excess elements in initializer"
    "22:21: error: too many initializers for scalar"
    "24:18: error: invalid initializer for struct/union"
    "26:18: error: invalid initializer for scalar"
    "28:37: error: excess elements in initializer"
    "30:30: error: excess elements in initializer")
foreach(row RANGE 1 10)
    math(EXPR _idx "${row} - 1")
    list(GET _static_init_loc_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.9-11-static-initializer-location-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_initializer_location.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-static-initializer-location-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-11-static-initializer-location-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "static_initializer_location\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #248: a static or thread struct/union object initialized from an expression
# of struct/union type, not a braced list, is an error (6.7.9p4): rows 1-7 at
# block scope, rows 8-9 a union at file scope. Each passes only on the error
# at the declarator's line and column, as for the file-scope struct form
# (#213). Rows 1-8 fail if a second error is reported; row 9's initializer is
# also not a constant expression, which is reported first, as it is for the
# file-scope struct form (`static struct S v = g;`).
add_standard_run_test(lang-6.7.9-04-static-aggregate-expression-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_aggregate_expression_controls.c)
set(_static_aggr_expr_pos "16:34" "18:34" "20:34" "22:33" "24:40" "26:28" "28:47" "30:9" "33:16")
foreach(row RANGE 1 9)
    math(EXPR _idx "${row} - 1")
    list(GET _static_aggr_expr_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-04-static-aggregate-expression-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_aggregate_expression.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-static-aggregate-expression-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-04-static-aggregate-expression-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "static_aggregate_expression\\.c:${_pos}: error: invalid initializer for struct/union"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    if(row LESS 9)
        set_tests_properties(std-lang-6.7.9-04-static-aggregate-expression-${row} PROPERTIES
            FAIL_REGULAR_EXPRESSION "error:.*error:")
    endif()
endforeach()
# #238: block-scope automatic struct/union initialized with an incompatible
# expression is a compile error at the declarator, as host cc reports it
# ("initializing 'struct T' with an expression of incompatible type").
add_test(
    NAME std-lang-6.7.9-05-block-struct-auto-incompatible-init
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_struct_auto_incompatible_init.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-05-block-struct-auto-incompatible-init.wasm
)
set_tests_properties(std-lang-6.7.9-05-block-struct-auto-incompatible-init PROPERTIES
    PASS_REGULAR_EXPRESSION "block_struct_auto_incompatible_init\\.c:11:14: error: invalid initializer for struct/union"
    FAIL_REGULAR_EXPRESSION "error:.*error:"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)

# #238 control row: block-scope automatic struct copy-init from a same-type
# object is valid (6.7.9p13); the fix must not reject it.
add_standard_run_test(lang-6.7.9-05-block-struct-auto-copy-init ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_struct_auto_copy_init.c)

# #259: a block-scope static or _Thread_local scalar initialized from an
# expression that is not constant is an error (6.7.9p4), at host cc's line and
# column (the operator of a binary operation, the `(` of a type-changing cast
# or a compound literal, otherwise the start of the expression); each row also
# fails if a second error is reported; rows 19-22 take the address of a
# file-scope _Thread_local object (thread storage, 6.6p9), rows 23-24 of one a
# block-scope extern _Thread_local declares; row 25 casts an address constant
# to an integer type (#280, 6.6p8, p9); row 26 takes the address of an element
# of a block-scope extern _Thread_local array (#274). Controls: constant
# initializers.
add_standard_run_test(lang-6.7.9-04-block-static-constant-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_static_constant_controls.c)
set(_block_static_nonconst_pos "22:20" "24:20" "26:23" "28:25" "30:21" "32:20" "34:20" "36:20" "38:21" "40:21" "42:21" "44:21" "46:20" "48:23" "50:34" "52:22" "54:23" "56:29" "58:21" "60:21" "62:21" "64:21" "67:21" "70:21" "73:21" "77:21")
foreach(row RANGE 1 26)
    math(EXPR _idx "${row} - 1")
    list(GET _block_static_nonconst_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-04-block-static-nonconstant-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_static_nonconstant.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-block-static-nonconstant-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-04-block-static-nonconstant-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "block_static_nonconstant\\.c:${_pos}: error: initializer element is not a compile-time constant"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #264: the same for each expression in the braced initializer of a
# block-scope static or _Thread_local array, struct or union, through nested
# braces, brace elision and designators; one error per initializer, at the
# first culprit, as host cc reports it (row 15 has two). Each row also fails
# if a second error is reported. Controls: constant elements, string literals.
add_standard_run_test(lang-6.7.9-04-block-static-aggregate-constant-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_static_aggregate_constant_controls.c)
set(_block_static_aggr_pos "22:25" "24:28" "26:31" "28:26" "30:25" "32:26" "34:26" "36:26" "38:26" "40:43" "42:37" "44:31" "46:27" "48:39" "50:25" "52:30")
foreach(row RANGE 1 16)
    math(EXPR _idx "${row} - 1")
    list(GET _block_static_aggr_pos ${_idx} _pos)
    add_test(
        NAME std-lang-6.7.9-04-block-static-aggregate-nonconstant-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_static_aggregate_nonconstant.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-block-static-aggregate-nonconstant-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-04-block-static-aggregate-nonconstant-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "block_static_aggregate_nonconstant\\.c:${_pos}: error: initializer element is not a compile-time constant"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #273: a member's value initializing a block-scope static is reported at the
# member name, as host cc does (rows 1-5); an element of a member array and a
# member array that decays at their start (rows 6-7). Entries are row:line:col;
# each row also fails if a second error is reported. Controls: the address of
# a member and `sizeof` of a member stay accepted.
add_standard_run_test(lang-6.7.9-04-block-static-member-constant-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_static_member_constant_controls.c)
foreach(entry "1:16:23" "2:18:24" "3:20:26" "4:22:31" "5:24:28" "6:26:20" "7:28:21")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    add_test(
        NAME std-lang-6.7.9-04-block-static-member-nonconstant-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_static_member_nonconstant.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-block-static-member-nonconstant-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-04-block-static-member-nonconstant-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "block_static_member_nonconstant\\.c:${line}:${col}: error: initializer element is not a compile-time constant"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #279: a file-scope (static or thread storage) object initialized with a
# scalar compound literal used by value, e.g. `(int){42}`, is an error
# (6.7.9p4, 6.6p7-p9). Entries are row:line; the line is asserted and each row
# also fails if a second error is reported. Controls: the address of a
# compound literal and an array one stay address constants.
foreach(entry "1:14" "2:16" "3:18" "4:20" "5:22" "6:24" "7:26" "8:28" "9:30")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    add_test(
        NAME std-lang-6.7.9-04-file-scope-compound-literal-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_file_scope_compound_literal_value.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-file-scope-compound-literal-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-04-file-scope-compound-literal-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "file_scope_compound_literal_value\\.c:${line}:[0-9]+: error: initializer element is not a compile-time constant"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.7.9-04-file-scope-compound-literal-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_file_scope_compound_literal_controls.c)
# #270: a file-scope initializer that is not constant (6.7.9p4, 6.6p7-p9) is
# reported once, at the subexpression host cc reports. Entries are
# row:line:column; each row also fails if a second error is reported. Row 10
# (the comma operator, 6.6p3) keeps the declarator position and its message.
# Controls: constant initializers with their values; `&*p` and `&p[i]` stay
# accepted.
foreach(entry "1:21:15" "2:23:9" "3:25:12" "4:27:11" "5:29:12" "6:31:12" "7:33:9" "8:35:9"
              "9:37:10" "10:39:5" "11:41:14" "12:43:9" "13:45:9" "14:47:12" "15:49:10"
              "16:51:9" "17:53:9" "18:55:15" "19:57:19" "20:59:20" "22:61:16")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    if(row EQUAL 10)
        set(_msg "initializer for object with static storage duration must be constant expression or string literal")
    else()
        set(_msg "initializer element is not a compile-time constant")
    endif()
    add_test(
        NAME std-lang-6.7.9-04-file-scope-nonconstant-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_file_scope_nonconstant.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-file-scope-nonconstant-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.9-04-file-scope-nonconstant-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.9_file_scope_nonconstant\\.c:${line}:${col}: error: ${_msg}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.7.9-04-file-scope-nonconstant-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_file_scope_nonconstant_controls.c)
add_test(
    NAME std-lang-6.7.9-04-file-scope-nonconstant-accepted
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_file_scope_nonconstant_accepted.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-04-file-scope-nonconstant-accepted.wasm
)
set_tests_properties(std-lang-6.7.9-04-file-scope-nonconstant-accepted PROPERTIES
    FAIL_REGULAR_EXPRESSION "error:"
    LABELS "standard;status-supported" TIMEOUT 30)
# #219: a diagnostic about a parenthesized operand as a whole is at its
# outermost `(`, as host cc does (6.5.1p5): array size (rows 1-3), static
# assertion (4-5), call argument (6-7); rows 8-9 are the same without
# parentheses. Each passes only on its error at host cc's line and column and
# fails if a second error is reported.
set(_paren_loc_pos
    "12:7: error: array size is negative"
    "14:24: error: array size is negative"
    "16:7: error: array size is negative"
    "18:16: error: static assertion failed: m"
    "20:33: error: static assertion failed: m"
    "22:45: error: passing argument 1 of 'f' has incompatible type"
    "24:48: error: passing argument 2 of 'g' has incompatible type"
    "26:8: error: array size is negative"
    "28:45: error: passing argument 1 of 'f' has incompatible type")
foreach(row RANGE 1 9)
    math(EXPR _idx "${row} - 1")
    list(GET _paren_loc_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.5.1-03-parenthesized-operand-location-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1_parenthesized_operand_location.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.1-03-parenthesized-operand-location-${row}.wasm
    )
    set_tests_properties(std-lang-6.5.1-03-parenthesized-operand-location-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "parenthesized_operand_location\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #230: a block-scope pointer-to-function declarator declares an object: it
# compiles with static, register and an initializer and gives host cc's values,
# and a use of it draws no "used but no external definition" warning.
add_standard_run_test(lang-6.7.6.3-09-block-function-pointer ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.3_block_function_pointer.c)
add_test(
    NAME std-lang-6.7.6.3-09-block-function-pointer-no-warning
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.3_block_function_pointer.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.6.3-09-block-function-pointer-no-warning.o
)
set_tests_properties(std-lang-6.7.6.3-09-block-function-pointer-no-warning PROPERTIES
    FAIL_REGULAR_EXPRESSION "warning:|error:"
    LABELS "standard;status-supported" TIMEOUT 30)
# #269: a pointer-to-array type name, `(int (*)[2])`, in a compound literal and
# in a cast (rows U1-U7); rows V1-V6 are controls.
add_standard_run_test(lang-6.7.7-01-pointer-to-array ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.7_type_name_pointer_to_array.c)
# #282: the same type names in a sizeof operand, `sizeof(int (*[2])[3])` and
# `sizeof (int (*)[2]){ &a }[0]` (rows R1-R2); rows C1-C2 are controls.
add_standard_run_test(lang-6.7.7-01-sizeof-pointer-to-array ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.7_sizeof_type_name_pointer_to_array.c)
# #285: a type name with a function layer in a sizeof operand, `sizeof(int (*[2])(int))`
# (rows A1-A4 and a _Static_assert); rows C1-C4 are controls.
add_standard_run_test(lang-6.7.7-01-sizeof-function-layer ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.7_sizeof_type_name_function_layer.c)
# #301: sizeof of a type name whose base is an array, pointer or struct
# typedef-name, `sizeof(T[2])`, at file and block scope and with a VLA typedef
# (rows A1-A9); rows C1-C4 are controls.
add_standard_run_test(lang-6.7.7-01-sizeof-typedef-base ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.7_sizeof_type_name_typedef_base.c)
# #301: a struct member declared with an array or struct typedef-name has
# at least that type's size and the next member does not overlap it
# (rows A1-A7); rows C1-C4 are controls.
add_standard_run_test(lang-6.7.2.1-01-member-typedef-type ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_member_typedef_type.c)
# #289: a compound literal whose type name has a function layer,
# `(int (*[2])(int)){ f, g }`, in sizeof and called through (rows A1-A5, U1-U4,
# V1-V2, P1); rows P2-P3 and C1-C6 are controls.
add_standard_run_test(lang-6.7.7-01-compound-literal-function-layer ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.7_compound_literal_function_layer.c)
# #263: the same kind of type names in a _Generic association (rows 1-4) and
# in _Alignof (rows 5-7); rows 8-14 are controls. Each row passes when it
# exits 0 (its value equals host cc's).
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 14)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.7-01-generic-alignof-type-name-${row}.wasm)
        add_test(
            NAME std-lang-6.7.7-01-generic-alignof-type-name-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.7_generic_alignof_type_name.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.7.7-01-generic-alignof-type-name-${row} PROPERTIES
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
# #218: an empty struct/union is an error at its keyword (6.7.2.1p1), and a
# member's zero or negative array size at the size (6.7.6.2p1), reported once
# per struct body; positions are host cc's -pedantic-errors. Each row passes
# only on its error and fails if a second error is reported. Controls: a
# flexible array member and positive sizes.
add_standard_run_test(lang-6.7.2.1-14-member-array-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_member_array_controls.c)
set(_empty_zero_pos
    "9:1: error: struct with no members"
    "11:1: error: union with no members"
    "13:15: error: struct with no members"
    "15:25: error: array size must be greater than zero"
    "18:18: error: array size is negative"
    "20:32: error: array size is negative"
    "22:34: error: array size must be greater than zero")
foreach(row RANGE 1 7)
    math(EXPR _idx "${row} - 1")
    list(GET _empty_zero_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.2.1-14-empty-zero-size-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_empty_and_zero_size_members.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.1-14-empty-zero-size-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.2.1-14-empty-zero-size-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "empty_and_zero_size_members\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #281: a struct/union member of variably modified type is an error at the
# member's name, once per declarator, at file and block scope (6.7.2.1p9,
# 6.7.6.2p2); positions are host cc's -pedantic-errors. Each row passes only
# on its error; row 9 has two declarators and needs both, in order, and
# fails on a third. Controls: integer constant expression bounds.
add_standard_run_test(lang-6.7.2.1-15-vla-member-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_vla_member_controls.c)
set(_vla_member_msg "error: member of a structure or union cannot have a variably modified type")
set(_vla_member_pos 11:17 13:16 15:28 17:24 19:19 21:17 23:32 25:33 27:17 29:17 31:17)
foreach(row RANGE 1 11)
    math(EXPR _idx "${row} - 1")
    list(GET _vla_member_pos ${_idx} _pos)
    if(row EQUAL 9)
        set(_pass "vla_member\\.c:27:17: ${_vla_member_msg}.*vla_member\\.c:27:23: ${_vla_member_msg}")
        set(_fail "error:.*error:.*error:")
    else()
        set(_pass "vla_member\\.c:${_pos}: ${_vla_member_msg}")
        set(_fail "error:.*error:")
    endif()
    add_test(
        NAME std-lang-6.7.2.1-15-vla-member-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_vla_member.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.1-15-vla-member-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.2.1-15-vla-member-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_pass}"
        FAIL_REGULAR_EXPRESSION "${_fail}"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #252: a bit-field constraint violation (6.7.2.1p4, p5) is reported once per
# struct/union body, however many declarations name the type, at file and
# block scope; positions are host cc's -pedantic-errors (a named bit-field's
# name, an unnamed one's type specifier, a non-constant width). Each row
# passes only on its error and fails if a second error is reported. Controls:
# valid bit-fields (run), and two structs with one violation each, which give
# exactly two errors in order (this control fails on master before #252 too).
add_standard_run_test(lang-6.7.2.1-05-bitfield-once-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_bitfield_error_once_controls.c)
set(_bf_wide "error: width of bit-field exceeds width of its type")
set(_bf_once_pos
    "12:16: ${_bf_wide}" "14:31: ${_bf_wide}" "16:16: ${_bf_wide}"
    "19:16: ${_bf_wide}" "21:15: ${_bf_wide}" "23:25: ${_bf_wide}"
    "25:16: ${_bf_wide}"
    "27:16: error: bit-field has negative width"
    "29:16: error: named bit-field has zero width"
    "31:19: error: bit-field has non-integral type"
    "33:20: error: bit-field width is not an integer constant expression"
    "35:12: ${_bf_wide}"
    "37:31: error: bit-field has negative width")
foreach(row RANGE 1 13)
    math(EXPR _idx "${row} - 1")
    list(GET _bf_once_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.2.1-05-bitfield-once-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_bitfield_error_once.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.1-05-bitfield-once-${row}.wasm
    )
    set_tests_properties(std-lang-6.7.2.1-05-bitfield-once-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "bitfield_error_once\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.7.2.1-05-bitfield-once-two-structs
    COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_bitfield_error_once_two.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.1-05-bitfield-once-two-structs.wasm
)
set_tests_properties(std-lang-6.7.2.1-05-bitfield-once-two-structs PROPERTIES
    PASS_REGULAR_EXPRESSION "bitfield_error_once_two\\.c:7:16: ${_bf_wide}.*bitfield_error_once_two\\.c:7:42: error: bit-field has negative width"
    FAIL_REGULAR_EXPRESSION "error:.*error:.*error:"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #246: `sizeof expr` in a file-scope initializer has its value (it was 0,
# and an aggregate holding one lost all its values).
add_standard_run_test(lang-6.5.3.4-06-sizeof-file-scope-init ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_sizeof_file_scope_init.c)
# #234: `sizeof (T){ ... }` without extra parentheses is sizeof of a compound
# literal: scalar, array, struct, designators, file scope, not evaluated, a
# postfix suffix (rows T1-T10); rows K1-K13 are controls.
add_standard_run_test(lang-6.5.3.4-01-sizeof-compound-literal ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_sizeof_compound_literal.c)
# #234: a VLA compound literal as the operand of sizeof without extra
# parentheses is reported once, as with them (6.5.2.5p1; row T11).
add_test(
    NAME std-lang-6.5.2.5-03-sizeof-vla-compound-literal
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_sizeof_vla_compound_literal.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.2.5-03-sizeof-vla-compound-literal.o
)
set_tests_properties(std-lang-6.5.2.5-03-sizeof-vla-compound-literal PROPERTIES
    PASS_REGULAR_EXPRESSION "6\\.5\\.2\\.5_sizeof_vla_compound_literal\\.c:9:29: error: variable length array type is not permitted in a compound literal"
    FAIL_REGULAR_EXPRESSION "error:.*error:"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #240: a compound literal is an expression of its type, so the constraints of
# the operator it is an operand of apply to it; a diagnostic about it as an
# operand is at its `(` (rows 2, 6). Each row passes only on its error at host
# cc's line and column and fails if a second error is reported. The control
# file holds valid uses of the same forms.
set(_cl_operand_pos
    "15:10: error: initializing a scalar with an expression of struct/union type"
    "17:17: error: operand of cast must have scalar type"
    "19:14: error: invalid operands to binary '\\+'"
    "21:20: error: cannot assign to a const-qualified object"
    "23:7: error: assigning a struct/union value to a scalar object"
    "25:7: error: passing argument 1 of 'g' has incompatible type")
foreach(row RANGE 1 6)
    math(EXPR _idx "${row} - 1")
    list(GET _cl_operand_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.5.2.5-05-operand-constraints-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_operand_constraints.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.2.5-05-operand-constraints-${row}.wasm
    )
    set_tests_properties(std-lang-6.5.2.5-05-operand-constraints-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "compound_literal_operand_constraints\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.5.2.5-05-operand-constraints-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.2.5_compound_literal_operand_controls.c)
# #239: a subscript with no pointer operand (rows 1-3, 5), `*` on a non-pointer
# (4) and ++/-- on an rvalue (6-11) are semantic errors at host cc's line and
# column (6.5.2.1p1, 6.5.3.2p2, 6.5.2.4p1, 6.5.3.1p1); each row passes only on
# its error and fails if a second error is reported. Controls: -ok.
add_standard_run_test(lang-6.5-operand-constraints-ok ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5_operand_constraints_ok.c)
set(_operand_constraints_pos
    "12:37: error: subscripted value is not an array or pointer"
    "14:37: error: subscripted value is not an array or pointer"
    "16:40: error: subscripted value is not an array or pointer"
    "18:36: error: indirection requires a pointer operand"
    "20:44: error: subscripted value is not an array or pointer"
    "22:27: error: operand of postfix \\+\\+/-- must be a modifiable lvalue"
    "24:29: error: operand of postfix \\+\\+/-- must be a modifiable lvalue"
    "26:26: error: operand of prefix \\+\\+/-- must be a modifiable lvalue"
    "28:44: error: operand of postfix \\+\\+/-- must be a modifiable lvalue"
    "30:28: error: operand of postfix \\+\\+/-- must be a modifiable lvalue"
    "32:26: error: operand of postfix \\+\\+/-- must be a modifiable lvalue")
foreach(row RANGE 1 11)
    math(EXPR _idx "${row} - 1")
    list(GET _operand_constraints_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.5-operand-constraints-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5_operand_constraints.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5-operand-constraints-${row}.wasm
    )
    set_tests_properties(std-lang-6.5-operand-constraints-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5_operand_constraints\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #290: an assignment (simple or compound) whose left operand is an rvalue by
# its kind (6.5.16p2) is an error at the assignment operator, in host cc's
# words (a cast in its own); at host cc's line and column except row 10, the
# cast, which host cc reports at the cast's `(` (28:29) and wvmcc at the `=`
# (Owner, 2026-11-05). Each row passes only on its error and fails if a second
# error is reported. Controls: -controls.
add_standard_run_test(lang-6.5.16-02-assign-non-lvalue-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.16_assign_to_non_lvalue_controls.c)
set(_assign_non_lvalue_pos
    "10:48: error: expression is not assignable"
    "12:38: error: expression is not assignable"
    "14:48: error: expression is not assignable"
    "16:38: error: expression is not assignable"
    "18:22: error: expression is not assignable"
    "20:36: error: expression is not assignable"
    "22:37: error: expression is not assignable"
    "24:48: error: expression is not assignable"
    "26:31: error: expression is not assignable"
    "28:36: error: assignment to cast is illegal, lvalue casts are not supported")
foreach(row RANGE 1 10)
    math(EXPR _idx "${row} - 1")
    list(GET _assign_non_lvalue_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.5.16-02-assign-non-lvalue-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.16_assign_to_non_lvalue.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.16-02-assign-non-lvalue-${row}.wasm
    )
    set_tests_properties(std-lang-6.5.16-02-assign-non-lvalue-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.16_assign_to_non_lvalue\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #235: a declared array of unknown size is completed from its initializer
# with brace elision at block scope too, a braced string literal initializes a
# character array as the string does (sized or not, every scope, compound
# literals, wide strings), and sema knows the size (_Static_assert, a bound).
add_standard_run_test(lang-6.7.9-13-declared-array-size ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_declared_array_size.c)
# #254: a restrict-qualified pointer to a function type (6.7.3p2), wherever
# it is declared or named, is an error at host cc's line and column; each row
# passes only on its error and fails if a second error is reported. Controls
# (restrict pointers to object types): -ok, which must compile with no
# diagnostic.
set(_restrict_fn_pos
    "9:6"
    "11:21"
    "13:14"
    "15:14"
    "17:14"
    "19:3"
    "21:6"
    "23:13"
    "25:1"
    "27:14"
    "29:19"
    "31:22"
    "33:19"
    "35:33"
    "37:27"
    "39:16"
    "41:31"
    "43:52"
    "45:35"
    "47:49"
    "49:32")
foreach(row RANGE 1 21)
    math(EXPR _idx "${row} - 1")
    list(GET _restrict_fn_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.3-02-restrict-function-pointer-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_restrict_function_pointer.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.3-02-restrict-function-pointer-${row}.o
    )
    set_tests_properties(std-lang-6.7.3-02-restrict-function-pointer-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.3_restrict_function_pointer\\.c:${_expect}: error: pointer to function type may not be 'restrict' qualified"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.7.3-02-restrict-function-pointer-ok
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_restrict_function_pointer_ok.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.3-02-restrict-function-pointer-ok.o
)
set_tests_properties(std-lang-6.7.3-02-restrict-function-pointer-ok PROPERTIES
    FAIL_REGULAR_EXPRESSION "warning:|error:"
    LABELS "standard;status-supported" TIMEOUT 30)
# #261: the same check in the type name of a compound literal under prefix ++
# (row 1) and not under it (row 2, a control), at host cc's line and column,
# reported once.
set(_restrict_cl_incdec_pos "9:30" "11:28")
foreach(row RANGE 1 2)
    math(EXPR _idx "${row} - 1")
    list(GET _restrict_cl_incdec_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7.3-02-restrict-compound-literal-incdec-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_restrict_compound_literal_incdec.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.3-02-restrict-compound-literal-incdec-${row}.o
    )
    set_tests_properties(std-lang-6.7.3-02-restrict-compound-literal-incdec-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.3_restrict_compound_literal_incdec\\.c:${_expect}: error: pointer to function type may not be 'restrict' qualified"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #260, #266: a `restrict` in the declaration specifiers that qualifies a
# non-pointer type (6.7.3p2) is an error at the `restrict` keyword, at host
# cc's line and column, at every scope and wherever specifiers appear. Rows
# 15 and 21 (two declarators) report it twice at the same position; every
# other row reports it once. Row 22 is a control: a restrict-qualified
# function-pointer typedef is #254's error only. Controls that must compile
# with no diagnostic: -ok.
set(_restrict_np_pos
    "12:22" "14:8" "18:1" "20:5" "22:27" "24:16" "26:31" "28:16" "30:27"
    "32:8" "34:13" "36:26" "38:9" "40:1" "42:17" "44:23" "46:37" "48:1"
    "50:18" "52:5" "54:5" "56:25")
foreach(row RANGE 1 22)
    math(EXPR _idx "${row} - 1")
    list(GET _restrict_np_pos ${_idx} _expect)
    set(_msg "restrict requires a pointer type")
    if(row EQUAL 22)
        set(_msg "pointer to function type may not be 'restrict' qualified")
    endif()
    set(_pass "6\\.7\\.3_restrict_non_pointer\\.c:${_expect}: error: ${_msg}")
    set(_fail "error:.*error:")
    if(row EQUAL 15 OR row EQUAL 21)
        set(_pass "${_pass}.*${_pass}")
        set(_fail "error:.*error:.*error:")
    endif()
    add_test(
        NAME std-lang-6.7.3-02-restrict-non-pointer-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_restrict_non_pointer.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.3-02-restrict-non-pointer-${row}.o
    )
    set_tests_properties(std-lang-6.7.3-02-restrict-non-pointer-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_pass}"
        FAIL_REGULAR_EXPRESSION "${_fail}"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.7.3-02-restrict-non-pointer-ok
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_restrict_non_pointer_ok.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.3-02-restrict-non-pointer-ok.o
)
set_tests_properties(std-lang-6.7.3-02-restrict-non-pointer-ok PROPERTIES
    FAIL_REGULAR_EXPRESSION "warning:|error:"
    LABELS "standard;status-supported" TIMEOUT 30)
# #175: wvmcc has no complex, imaginary or atomic types (it defines
# __STDC_NO_COMPLEX__ and __STDC_NO_ATOMICS__), so each use of _Complex
# (6.7.2p3), _Imaginary (not a type specifier without annex G, 6.7.2p1),
# _Atomic ( type-name ) (6.7.2.4p2) and the _Atomic qualifier (6.7.3p3) is an
# error at the keyword; host cc supports them, so the location is the
# keyword's. An undeclared identifier used as a type name is an error at the
# identifier, where host cc reports it (6.7.2p2). Entries are
# id:test-name:file:row:line:column:message; each row passes only on its error.
foreach(entry
        "6.7.2-03:complex-unsupported:6.7.2_complex_unsupported.c:1:7:8:'_Complex' is not supported"
        "6.7.2-03:complex-unsupported:6.7.2_complex_unsupported.c:2:9:7:'_Complex' is not supported"
        "6.7.2-03:complex-unsupported:6.7.2_complex_unsupported.c:3:11:1:'_Complex' is not supported"
        "6.7.2-03:complex-unsupported:6.7.2_complex_unsupported.c:4:13:1:'_Complex' is not supported"
        "6.7.2-03:complex-unsupported:6.7.2_complex_unsupported.c:5:15:21:'_Complex' is not supported"
        "6.7.2-03:complex-unsupported:6.7.2_complex_unsupported.c:6:17:33:'_Complex' is not supported"
        "6.7.2-05:imaginary-unsupported:6.7.2_imaginary_unsupported.c:1:6:8:'_Imaginary' is not supported"
        "6.7.2-05:imaginary-unsupported:6.7.2_imaginary_unsupported.c:2:8:1:'_Imaginary' is not supported"
        "6.7.2.4-02:atomic-specifier-unsupported:6.7.2.4_atomic_specifier_unsupported.c:1:7:1:'_Atomic' is not supported.*6\\.7\\.2\\.4p2"
        "6.7.2.4-02:atomic-specifier-unsupported:6.7.2.4_atomic_specifier_unsupported.c:2:9:26:'_Atomic' is not supported.*6\\.7\\.2\\.4p2"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:1:11:1:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:2:13:15:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:3:15:7:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:4:17:32:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:5:19:14:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:6:21:12:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.3-08:atomic-qualifier-unsupported:6.7.3_atomic_qualifier_unsupported.c:7:23:76:'_Atomic' is not supported.*6\\.7\\.3p3"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:1:7:9:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:2:9:1:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:3:11:1:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:4:13:23:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:5:15:8:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:6:17:12:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:7:19:8:unknown type name 'undeclared_t'"
        "6.7.2-02:unknown-type-name:6.7.2_unknown_type_name.c:8:21:9:unknown type name 'undeclared_t'")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 id)
    list(GET _parts 1 tname)
    list(GET _parts 2 file)
    list(GET _parts 3 row)
    list(GET _parts 4 line)
    list(GET _parts 5 col)
    list(GET _parts 6 msg)
    string(REPLACE "." "\\." file_rx "${file}")
    add_test(
        NAME std-lang-${id}-${tname}-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/${file}
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-${id}-${tname}-${row}.o
    )
    set_tests_properties(std-lang-${id}-${tname}-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "${file_rx}:${line}:${col}: error: ${msg}"
        LABELS "standard;compile-fail;status-by-design" TIMEOUT 30)
endforeach()
set_tests_properties(
    std-lang-6.7.2-02-unknown-type-name-1 std-lang-6.7.2-02-unknown-type-name-2
    std-lang-6.7.2-02-unknown-type-name-3 std-lang-6.7.2-02-unknown-type-name-4
    std-lang-6.7.2-02-unknown-type-name-5 std-lang-6.7.2-02-unknown-type-name-6
    std-lang-6.7.2-02-unknown-type-name-7 std-lang-6.7.2-02-unknown-type-name-8
    PROPERTIES LABELS "standard;compile-fail;status-supported")
# #175 (c): `sizeof(undeclared_t *)` was already rejected; this row guards it.
add_test(
    NAME std-lang-6.5.1-04-sizeof-type-name
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
            -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1_undeclared_sizeof_type_name.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.1-04-sizeof-type-name.o
)
set_tests_properties(std-lang-6.5.1-04-sizeof-type-name PROPERTIES
    PASS_REGULAR_EXPRESSION "6\\.5\\.1_undeclared_sizeof_type_name\\.c:4:37: error: use of undeclared identifier 'undeclared_t'"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
add_standard_run_test(lang-6.7.2-03-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2_type_keyword_controls.c)
# #258: _Alignof applied to an expression is not C17 (6.5.3p1) and is
# reported at the _Alignof keyword, at host cc's (-pedantic-errors) line and
# column. Each row passes only on that error. Rows 12 (enumerator) and 13
# (array bound) omit the single-error check, in case a follow-on error is
# reported there; as measured, each reports only this one error. The -ok
# control (type-name forms) must compile cleanly.
set(_alignof_expr_pos "15:20" "17:20" "19:16" "21:16" "23:16" "25:16" "27:16"
    "29:16" "31:16" "33:16" "35:16" "37:13" "39:11" "41:21" "43:10" "45:62"
    "47:55" "49:50" "51:56" "53:21")
foreach(row RANGE 1 20)
    math(EXPR _idx "${row} - 1")
    list(GET _alignof_expr_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.5.3.4-07-alignof-expression-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_alignof_expression.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.3.4-07-alignof-expression-${row}.o
    )
    set_tests_properties(std-lang-6.5.3.4-07-alignof-expression-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.3\\.4_alignof_expression\\.c:${_expect}: error: '_Alignof' applied to an expression is not allowed in ISO C17; use a parenthesized type name"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    if(NOT row EQUAL 12 AND NOT row EQUAL 13)
        set_tests_properties(std-lang-6.5.3.4-07-alignof-expression-${row} PROPERTIES
            FAIL_REGULAR_EXPRESSION "error:.*error:")
    endif()
endforeach()
add_test(
    NAME std-lang-6.5.3.4-07-alignof-expression-ok
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_alignof_expression_ok.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.3.4-07-alignof-expression-ok.o
)
set_tests_properties(std-lang-6.5.3.4-07-alignof-expression-ok PROPERTIES
    FAIL_REGULAR_EXPRESSION "warning:|error:"
    LABELS "standard;status-supported" TIMEOUT 30)
# #202: a negative index designator is diagnosed at the index, at either scope
# (6.7.9p6). Rows 1-5 pass only on the error at their index's line and column;
# row 6 (index 0) must compile. The column is one past host cc's: wvmcc places
# a unary minus expression at its operand (#212).
# #212: at the `-` of the index, as host cc reports it.
set(_index_negative_pos "8:26" "10:36" "12:22" "14:32" "16:39")
foreach(row RANGE 1 6)
    add_test(
        NAME std-lang-6.7.9-11-designator-index-negative-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_designator_index_negative.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.9-11-designator-index-negative-${row}.wasm
    )
    if(row LESS 6)
        math(EXPR _idx "${row} - 1")
        list(GET _index_negative_pos ${_idx} _pos)
        set_tests_properties(std-lang-6.7.9-11-designator-index-negative-${row} PROPERTIES
            PASS_REGULAR_EXPRESSION "negative\\.c:${_pos}: error: designator index is negative"
            LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    else()
        set_tests_properties(std-lang-6.7.9-11-designator-index-negative-${row} PROPERTIES
            FAIL_REGULAR_EXPRESSION "error"
            LABELS "standard;status-supported" TIMEOUT 30)
    endif()
endforeach()
# #212: a unary-operator expression is located at its operator and a cast at
# its `(`. Row 2's `(` belongs to a parenthesized expression; since #219 the
# array size there is at that `(`, as host cc (8:7). The cast row of
# 6.5.4_cast_pointer_to_float.c checks that its diagnostic stays on the operand.
foreach(entry "1:6:8" "2:8:7" "3:10:7")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    add_test(
        NAME std-lang-6.5.3-span-column-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3_unary_cast_span_column.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.3-span-column-${row}.o
    )
    set_tests_properties(std-lang-6.5.3-span-column-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.3_unary_cast_span_column\\.c:${line}:${col}: error: array size is negative"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.5.4-02-column
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
            -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.4_cast_pointer_to_float.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.4-02-column.o
)
set_tests_properties(std-lang-6.5.4-02-column PROPERTIES
    PASS_REGULAR_EXPRESSION "6\\.5\\.4_cast_pointer_to_float\\.c:11:24: error: pointer cannot be cast to or from a floating type"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
# #211: 6.5.3.3p1 operand types of unary + - ~ !. Each row passes only on its
# diagnostic at the operator, where host cc reports it. Entries are
# row:line:column:operator:required-type. The controls keep their values.
foreach(entry
        "1:10:12:-:arithmetic" "2:12:12:+:arithmetic" "3:14:13:-:arithmetic"
        "4:16:13:+:arithmetic" "5:18:13:-:arithmetic" "6:20:13:+:arithmetic"
        "7:22:12:~:integer" "8:24:13:~:integer" "9:26:13:~:integer"
        "10:28:17:~:integer" "11:30:12:!:scalar" "12:32:12:!:scalar")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    list(GET _parts 3 op)
    list(GET _parts 4 kind)
    string(REPLACE "+" "\\+" op_rx "${op}")
    add_test(
        NAME std-lang-6.5.3.3-05-operand-type-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.3_unary_operand_type.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.3.3-05-operand-type-${row}.o
    )
    set_tests_properties(std-lang-6.5.3.3-05-operand-type-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.3\\.3_unary_operand_type\\.c:${line}:${col}: error: operand of unary '${op_rx}' must have ${kind} type"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.5.3.3-05-operand-type-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.3_unary_operand_type_controls.c)
# #222: 6.7.1p2 at most one storage-class specifier (_Thread_local may go with
# static or extern). Each row passes only on its diagnostic at the specifier
# host cc reports. Entries are row:line:column:kind:specifier, kind c = cannot
# combine with that previous specifier, d = that specifier repeated (host cc
# only warns on d rows). One row is also checked in link mode.
foreach(entry
        "1:8:8:c:static" "2:10:8:c:extern" "3:12:9:c:typedef" "4:14:8:c:static"
        "5:16:9:c:typedef" "6:18:20:c:auto" "7:20:24:c:register" "8:22:22:c:static"
        "9:24:16:c:register" "10:26:15:c:_Thread_local" "11:28:29:c:_Thread_local"
        "12:30:22:c:static" "13:32:8:d:static" "14:34:8:d:extern"
        "15:36:9:d:typedef" "16:38:15:d:_Thread_local")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    list(GET _parts 3 kind)
    list(GET _parts 4 spec)
    if(kind STREQUAL "c")
        set(msg "cannot combine with previous '${spec}' declaration specifier")
    else()
        set(msg "duplicate storage-class specifier '${spec}' \\(at most one is allowed\\)")
    endif()
    add_test(
        NAME std-lang-6.7.1-02-storage-class-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.1_storage_class_combinations.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.1-02-storage-class-${row}.o
    )
    set_tests_properties(std-lang-6.7.1-02-storage-class-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.1_storage_class_combinations\\.c:${line}:${col}: error: ${msg}"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.7.1-02-storage-class-link
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=1
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.1_storage_class_combinations.c
            -L ${RUNTIME_LIBDIR} -lc
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.1-02-storage-class-link.wasm
)
set_tests_properties(std-lang-6.7.1-02-storage-class-link PROPERTIES
    PASS_REGULAR_EXPRESSION "6\\.7\\.1_storage_class_combinations\\.c:8:8: error: cannot combine with previous 'static' declaration specifier"
    LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
add_test(
    NAME std-lang-6.7.1-02-storage-class-controls
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
            -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.1_storage_class_combinations_controls.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.1-02-storage-class-controls.o
)
set_tests_properties(std-lang-6.7.1-02-storage-class-controls PROPERTIES
    FAIL_REGULAR_EXPRESSION "error"
    LABELS "standard;status-supported" TIMEOUT 30)
# #188: a braced clause met during brace elision fills the current subobject;
# a braced scalar initializer takes its value (6.7.9p11, p17, p20).
add_standard_run_test(lang-6.7.9-11-block-braced-clause-elision ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_braced_clause_in_elision.c)
# #208: a bit-field member's initializer sets only that field's bits of the
# storage unit (6.7.9p17-p19, 6.7.2.1p10), at file/block scope and as a static.
add_standard_run_test(lang-6.7.9-10-bitfield-initializers ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_bitfield_initializers.c)
# #223: an automatic aggregate's subobjects that a brace list leaves out are
# zero (6.7.9p21), checked on a stack filled with 0x55 first.
add_standard_run_test(lang-6.7.9-12-block-partial-init-zero ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_block_partial_init_zero.c)
# #224: a bit-field among an anonymous member's members is read, assigned and
# compound-assigned at its own bits (6.7.2.1p13, p10).
add_standard_run_test(lang-6.7.2.1-09-anonymous-member-bitfield ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_anonymous_member_bitfield.c)

# #185: an expression statement that starts with an identifier is parsed with
# the precedence and associativity of any other expression (6.5).
add_standard_run_test(lang-6.8.3-identifier-start-precedence ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.3_expression_statement_identifier_precedence.c)
# #210: a for clause-1 expression may start with any token, not only a keyword
# or an identifier (6.8.5.3p1); rows 8-9 are controls.
add_standard_run_test(lang-6.8.5.3-01-clause1-expression-start ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.5.3_for_clause1_expression_start.c)

# #156: conversions to/from unsigned types at every as-if-by-assignment site
# (initializer, assignment, return, argument, member), not only at a cast.
add_standard_run_test(lang-6.3.1.4-unsigned-sites ${CMAKE_CURRENT_SOURCE_DIR}/language/6.3_conversions/6.3.1.4_unsigned_conversion_sites.c)

# --- `stdout` Verify mode: run on wasmvm and diff captured stdout vs a fixture ---
# add_standard_stdout_test(<name> <source> <expected-file>)
function(add_standard_stdout_test name source expected)
    if(NOT WASMVM_EXECUTABLE)
        return()
    endif()
    set(status supported)
    if(ARGC GREATER 3)
        set(status "${ARGV3}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${source}' -L '${RUNTIME_LIBDIR}' -lc -o '${out}' && sh '${CMAKE_CURRENT_SOURCE_DIR}/run_standard_stdout.sh' '${WASMVM_EXECUTABLE}' '${out}' '${expected}'"
    )
    set_tests_properties(std-${name} PROPERTIES
        LABELS "standard;stdout;status-${status}" TIMEOUT 15)
endfunction()

# add_standard_stderr_test(<name> <source> <expected> [status]) — like
# add_standard_stdout_test but diffs the program's *combined* output (2>&1) and
# ignores its exit status. For diagnostics the standard sends to stderr that
# also terminate abnormally (e.g. a failed `assert` calling abort).
function(add_standard_stderr_test name source expected)
    if(NOT WASMVM_EXECUTABLE)
        return()
    endif()
    set(status supported)
    if(ARGC GREATER 3)
        set(status "${ARGV3}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND ${CMAKE_COMMAND} -E env sh -c
            "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' '${source}' -L '${RUNTIME_LIBDIR}' -lc -o '${out}' && sh '${CMAKE_CURRENT_SOURCE_DIR}/run_standard_stderr.sh' '${WASMVM_EXECUTABLE}' '${out}' '${expected}'"
    )
    set_tests_properties(std-${name} PROPERTIES
        LABELS "standard;stdout;status-${status}" TIMEOUT 15)
endfunction()

# §7.21 <stdio.h> — formatted/character output (LIBC-stdio-*). printf/puts use
# small, wasmvm-safe call graphs.
set(STDIO_DIR ${CMAKE_CURRENT_SOURCE_DIR}/libc/stdio)
add_standard_stdout_test(libc-stdio-puts          ${STDIO_DIR}/puts.c          ${STDIO_DIR}/puts.expected)
add_standard_stdout_test(libc-stdio-putchar       ${STDIO_DIR}/putchar.c       ${STDIO_DIR}/putchar.expected)
add_standard_stdout_test(libc-stdio-printf-int    ${STDIO_DIR}/printf_int.c    ${STDIO_DIR}/printf_int.expected)
add_standard_stdout_test(libc-stdio-printf-width  ${STDIO_DIR}/printf_width.c  ${STDIO_DIR}/printf_width.expected)
add_standard_stdout_test(libc-stdio-printf-flags  ${STDIO_DIR}/printf_flags.c  ${STDIO_DIR}/printf_flags.expected)
add_standard_stdout_test(libc-stdio-printf-string ${STDIO_DIR}/printf_string.c ${STDIO_DIR}/printf_string.expected)
add_standard_stdout_test(libc-stdio-printf-long   ${STDIO_DIR}/printf_long.c   ${STDIO_DIR}/printf_long.expected)
# #157: %f of magnitudes >= 2^63 prints the full, exact integral part.
add_standard_stdout_test(libc-stdio-printf-float-large ${STDIO_DIR}/printf_float_large.c ${STDIO_DIR}/printf_float_large.expected)
# #159, #160: %e keeps a negative sign, and a mantissa that rounds up to 10
# carries into the exponent.
add_standard_stdout_test(libc-stdio-printf-float-exp ${STDIO_DIR}/printf_float_exp.c ${STDIO_DIR}/printf_float_exp.expected)

# --- `compile-fail` Verify mode (unblocked by #80) ---
# An ill-formed (constraint/syntax-violating) TU must be REJECTED. The test
# command is just `wvmcc`; WILL_FAIL inverts it, so the test passes iff wvmcc
# exits non-zero. Message text is not asserted (no stable diagnostic IDs).
#
# Only constraints wvmcc actually diagnoses today are listed here (each was
# empirically confirmed to be rejected). The semantic constraint diagnostics
# added for issue #83 — sizeof(void), assign-to-const/array, sizeof(function),
# pointer + pointer, `.` on a non-struct, struct/union tag-kind mismatch,
# too-many-arguments, redefinition of a block-scope object, negative/too-wide/
# non-integral bit-field width, non-positive array size, and a non-scalar `?:`
# controlling operand — are now enforced (their catalog rows are `supported`
# and materialized by the generated scaffold below).
function(add_standard_compile_fail name source)
    set(status supported)
    if(ARGC GREATER 2)
        set(status "${ARGV2}")
    endif()
    set(out ${CMAKE_CURRENT_BINARY_DIR}/${name}.wasm)
    add_test(
        NAME std-${name}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR}
                ${source} -o ${out}
    )
    set_tests_properties(std-${name} PROPERTIES
        WILL_FAIL TRUE LABELS "standard;compile-fail;status-${status}" TIMEOUT 30)
endfunction()

# 6.4 / 6.5 expressions
add_standard_compile_fail(lang-6.4-stray-token        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/stray_token.c)
# #168: a u/U/L character constant must be one code unit (docs/spec.md).
add_standard_compile_fail(lang-6.4.4.4-05-not-one-unit ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.4_wide_char_not_one_unit.c)
add_standard_compile_fail(lang-6.4.4.4-05-multichar    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.4_lexical/6.4.4.4_wide_char_multichar.c)
add_standard_compile_fail(lang-6.5.1-undeclared       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/undeclared_identifier.c)
# #215: an undeclared name in a file-scope initializer is an error at its use
# (it used to be a warning, and the initializer became null). Entries are
# row:line:column, the location host cc reports. The control file declares
# names with linkage at file and block scope and must still compile.
foreach(entry "1:6:34" "2:8:18" "3:10:11")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    add_test(
        NAME std-lang-6.5.1-04-file-scope-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1_undeclared_file_scope_initializer.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.1-04-file-scope-${row}.o
    )
    set_tests_properties(std-lang-6.5.1-04-file-scope-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.1_undeclared_file_scope_initializer\\.c:${line}:${col}: error: use of undeclared identifier"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.5.1-04-linkage-declarations
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
            -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1_block_scope_linkage_declarations.c
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.1-04-linkage-declarations.o
)
set_tests_properties(std-lang-6.5.1-04-linkage-declarations PROPERTIES
    FAIL_REGULAR_EXPRESSION "error"
    LABELS "standard;status-supported" TIMEOUT 30)
# #221: a name used before its declaration is undeclared at that point
# (6.2.1p7), even though it is declared further down; each row passes only on
# the error at the use, where host cc reports it (entries row:line:column:name).
foreach(entry "1:7:18:v" "2:10:11:v" "3:13:10:a" "4:16:16:v" "5:19:9:E1"
              "6:22:22:w" "7:25:24:w" "8:28:22:h")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    list(GET _parts 2 col)
    list(GET _parts 3 name)
    add_test(
        NAME std-lang-6.5.1-04-use-before-declaration-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                -c ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1_use_before_declaration.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.1-04-use-before-declaration-${row}.o
    )
    set_tests_properties(std-lang-6.5.1-04-use-before-declaration-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.1_use_before_declaration\\.c:${line}:${col}: error: use of undeclared identifier '${name}'"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.5.1-04-use-before-declaration-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1_use_before_declaration_controls.c)
add_standard_compile_fail(lang-6.5.2.1-subscript      ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/subscript_non_array.c)
add_standard_compile_fail(lang-6.5.3.2-deref          ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/deref_non_pointer.c)
# #239: these two passed on a failed module validation (a nonzero exit, with
# no semantic error); they now pass only on the semantic error, at host cc's
# line and column (WILL_FAIL off: the expected error is matched instead).
set_tests_properties(std-lang-6.5.2.1-subscript PROPERTIES WILL_FAIL FALSE
    PASS_REGULAR_EXPRESSION "subscript_non_array\\.c:2:34: error: subscripted value is not an array or pointer")
set_tests_properties(std-lang-6.5.3.2-deref PROPERTIES WILL_FAIL FALSE
    PASS_REGULAR_EXPRESSION "deref_non_pointer\\.c:2:33: error: indirection requires a pointer operand")
# 6.7 declarations
add_standard_compile_fail(lang-6.7-empty-decl         ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/empty_declaration.c)
# 6.7.2.1p4 — a bit-field's width must be a nonnegative ICE (issue #83). The
# scaffold covers the "exceeds type width" sub-case (lang-6.7.2.1-05); this
# pins the negative-width sub-case as well.
add_standard_compile_fail(lang-6.7.2.1-negwidth       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.1_bitfield_negative_width.c)
add_standard_compile_fail(lang-6.7-incompatible-redecl ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/incompatible_redecl.c)
# #193: a function redeclared with the same number of parameters but an
# incompatible type (6.7p4, 6.7.6.3p15) is an error at the later declarator's
# name, the line and column host cc reports; a second error fails the row.
# The control file holds compatible redeclarations that must still compile.
add_standard_run_test(lang-6.7-04-compatible-prototype-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7_compatible_prototype_controls.c)
set(_conflicting_prototype_pos "14:12: error: incompatible declaration for 'f'"
    "17:5: error: incompatible declaration for 'g'"
    "20:5: error: incompatible declaration for 'k'"
    "23:5: error: incompatible declaration for 'e'")
foreach(row RANGE 1 4)
    math(EXPR _idx "${row} - 1")
    list(GET _conflicting_prototype_pos ${_idx} _expect)
    add_test(
        NAME std-lang-6.7-04-conflicting-prototype-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7_conflicting_prototype.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7-04-conflicting-prototype-${row}.wasm
    )
    set_tests_properties(std-lang-6.7-04-conflicting-prototype-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "conflicting_prototype\\.c:${_expect}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_compile_fail(lang-6.7.2.2-enum-dup       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/enum_duplicate.c)
# #241: a later `enum E` (no list) is a reference to the first definition, not
# a duplicate — must compile and run clean; control for the second-definition
# row below, which still rejects with "duplicate enum tag definition" at 2:13.
add_standard_run_test(lang-6.7.2.3-06-enum-tag-reference ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.3_enum_tag_reference.c supported)
add_test(NAME std-lang-6.7.2.3-06-enum-tag-redefinition COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.3_enum_tag_redefinition.c -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.3-06-enum-tag-redefinition.wasm)
set_tests_properties(std-lang-6.7.2.3-06-enum-tag-redefinition PROPERTIES PASS_REGULAR_EXPRESSION "error: duplicate enum tag definition for 'E'" LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
add_standard_compile_fail(lang-6.7.2.3-redefine-struct ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/redefine_struct.c)
add_standard_compile_fail(lang-6.7.9-excess-init      ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/excess_initializer.c)
add_standard_compile_fail(lang-6.7.9-excess-init-struct ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.9_static_brace_elision_excess.c)
# #173: R1-R10 are the inventory's repros of variably modified types, which
# wvmcc rejected while it defined __STDC_NO_VLA__ (until #299); the test names
# keep "no-vla". An enumeration constant is a constant array bound inside a
# function too. The compile-fail harness
# checks only that compilation fails, not the message. #293/#294: a block-scope
# VLA is supported, so R1, R2, R7 and the shadowed-enumerator bound now run and
# check the run-time values; #295: so do R6 and R8.
add_standard_run_test(lang-6.7.6.2-no-vla-block-array            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_block_array.c)
add_standard_run_test(lang-6.7.6.2-no-vla-block-array-write      ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_block_array_write.c)
add_standard_run_test(lang-6.7.6.2-no-vla-param-outermost        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_param_outermost.c)
add_standard_run_test(lang-6.7.6.2-no-vla-param-inner-def        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_param_inner_definition.c)
add_standard_run_test(lang-6.7.6.2-no-vla-param-inner-proto      ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_param_inner_prototype.c)
add_standard_run_test(lang-6.7.6.2-no-vla-pointer-to-vla         ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_pointer_to_vla.c)
add_standard_run_test(lang-6.7.6.2-no-vla-sizeof-type-name       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_sizeof_type_name.c)
add_standard_run_test(lang-6.7.6.2-no-vla-typedef                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_no_vla_typedef.c)
add_standard_run_test(lang-6.7.6.2-enum-bound-block-scope        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_enum_bound_block_scope.c)
add_standard_run_test(lang-6.7.6.2-enum-bound-shadowed           ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_enum_bound_shadowed.c)
# #293/#294: block-scope VLAs, allocated on the shadow stack and released when
# execution leaves their scope (6.2.4p7). The release rows loop far past the
# shadow stack's size, so a VLA that is not released makes them trap.
add_standard_run_test(lang-6.7.6.2-03-block-vla      ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla.c)
add_standard_run_test(lang-6.7.6.2-03-bound-once     ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_bound_once.c)
add_standard_run_test(lang-6.7.6.2-03-layout         ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_layout.c)
add_standard_run_test(lang-6.7.6.2-03-large-frame    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_large_frame.c)
add_standard_run_test(lang-6.7.6.2-03-grow           ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_grow.c)
add_standard_run_test(lang-6.7.6.2-03-multidim       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_multidim.c)
add_standard_run_test(lang-6.7.6.2-03-pointer-to-vla ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_pointer_to_vla.c)
add_standard_run_test(lang-6.7.8-05-typedef-vm       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.8_typedef_vm.c)
add_standard_run_test(lang-6.5.3.4-04-sizeof-vla     ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_sizeof_vla.c)
foreach(path IN ITEMS fallthrough loop break continue goto_out goto_back return nested)
    string(REPLACE "_" "-" _name "${path}")
    add_standard_run_test(lang-6.2.4-07-vla-release-${_name}
        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.2_concepts/6.2.4_vla_release_${path}.c)
endforeach()
# A bound that is not greater than zero (6.7.6.2p5) traps before `return 0`.
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 6)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.6.2-03-bound-trap-${row}.wasm)
        add_test(
            NAME std-lang-6.7.6.2-03-bound-trap-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_bound_trap.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.7.6.2-03-bound-trap-${row} PROPERTIES
            PASS_REGULAR_EXPRESSION "lang-6\\.7\\.6\\.2-03-bound-trap-${row}\\.wasm: unreachable"
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
    # #298: a VLA too large to allocate traps at its declaration. Entries are
    # name:row:extra wvmcc flags; rows 1-3 overflow the byte count or the end
    # address, row 4 is past mem[1]'s maximum. #295: row 5 overflows the product
    # of two counts, row 6 is a 2-D VLA past mem[1]'s maximum, row 7 a pointer to
    # a VLA type past 2^60 bytes. No row asks for a large VLA without a maximum:
    # WasmVM would try to allocate it.
    foreach(entry IN ITEMS "size-trap-1:1:" "size-trap-2:2:" "size-trap-3:3:"
                           "size-trap-4:4:--max-memory=1:16"
                           "size-trap-5:5:" "size-trap-6:6:--max-memory=1:16"
                           "size-trap-7:7:"
                           "size-trap-fs:1:-ffreestanding")
        string(REGEX MATCH "^([^:]+):([0-9]+):(.*)$" _m "${entry}")
        set(_name lang-6.7.6.2-03-${CMAKE_MATCH_1})
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/${_name}.wasm)
        if(CMAKE_MATCH_3 STREQUAL "-ffreestanding")
            set(_link "")
        else()
            set(_link "-L '${RUNTIME_LIBDIR}' -lc")
        endif()
        add_test(
            NAME std-${_name}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> ${CMAKE_MATCH_3} -DROW=${CMAKE_MATCH_2} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_size_trap.c' ${_link} -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        string(REPLACE "." "\\." _re "${_name}")
        set_tests_properties(std-${_name} PROPERTIES
            PASS_REGULAR_EXPRESSION "${_re}\\.wasm: unreachable"
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
# Entries are name:row:line:column:message; each row fails if a second error is
# reported.
foreach(entry IN ITEMS
        "lang-6.7.6.2-04-static:1:11:16:variable length array cannot have static or thread storage duration \\(C17 6\\.7\\.6\\.2p2\\)"
        "lang-6.7.6.2-04-thread-local:2:13:30:variable length array cannot have static or thread storage duration \\(C17 6\\.7\\.6\\.2p2\\)"
        "lang-6.7.6.2-04-extern:3:15:16:variable length array cannot have linkage \\(C17 6\\.7\\.6\\.2p2\\)"
        "lang-6.7.9-03-vla-init:4:17:9:variable length array cannot be initialized \\(C17 6\\.7\\.9p3\\)"
        "lang-6.7.6.2-04-extern-vm:9:19:18:object with variably modified type cannot have linkage \\(C17 6\\.7\\.6\\.2p2\\)"
        "lang-6.5.1.1-vm-association:10:22:24:'_Generic' association has a variably modified type \\(C17 6\\.5\\.1\\.1p2\\)"
        "lang-6.6-vm-sizeof-enum:11:25:16:enumerator value must be an integer constant expression"
        "lang-6.7.6.2-04-typedef-static:12:29:14:variable length array cannot have static or thread storage duration \\(C17 6\\.7\\.6\\.2p2\\)"
        "lang-6.7.2.1-15-typedef-member:13:32:18:member of a structure or union cannot have a variably modified type \\(C17 6\\.7\\.2\\.1p9, 6\\.7\\.6\\.2p2\\)"
        "lang-6.5.1.1-vm-typedef-association:14:35:24:'_Generic' association has a variably modified type \\(C17 6\\.5\\.1\\.1p2\\)"
        "lang-6.5.2.5-vla-typedef-literal:15:38:12:variable length array type is not permitted in a compound literal")
    string(REGEX MATCH "^([^:]+):([0-9]+):([0-9]+):([0-9]+):(.*)$" _m "${entry}")
    set(_name ${CMAKE_MATCH_1})
    add_test(
        NAME std-${_name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${CMAKE_MATCH_2}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_block_vla_constraints.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/${_name}.o
    )
    set_tests_properties(std-${_name} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.6\\.2_block_vla_constraints\\.c:${CMAKE_MATCH_3}:${CMAKE_MATCH_4}: error: ${CMAKE_MATCH_5}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #299: the variably modified types wvmcc does not support share one message.
# Entries are name:row:line:column. Rows 10 and 11 (`__builtin_offsetof`) also
# report a second error, so only the other rows fail on a second one.
foreach(entry IN ITEMS
        "def-return:1:12:17" "block-function:2:14:41" "block-extern-function:3:16:48"
        "block-function-typedef:4:18:58" "file-sizeof:5:21:18" "file-alignas:6:24:14"
        "file-cast:7:27:25" "prototype-param-sizeof:8:29:32" "definition-param-sizeof:9:31:34"
        "offsetof:10:34:66" "offsetof-volatile:11:37:75")
    string(REGEX MATCH "^([^:]+):([0-9]+):([0-9]+):([0-9]+)$" _m "${entry}")
    set(_name lang-6.7.6.2-vm-not-supported-${CMAKE_MATCH_1})
    set(_row ${CMAKE_MATCH_2})
    add_test(
        NAME std-${_name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${_row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_vm_type_not_supported.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/${_name}.o
    )
    set_tests_properties(std-${_name} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.6\\.2_vm_type_not_supported\\.c:${CMAKE_MATCH_3}:${CMAKE_MATCH_4}: error: variably modified type is not supported here"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
    if(_row LESS 10)
        set_tests_properties(std-${_name} PROPERTIES FAIL_REGULAR_EXPRESSION "error:.*error:")
    endif()
endforeach()
# #349: LANG-6.2.7-05, the composite of a VLA type and another array type, is
# deferred: no composite type is built, so rows 1 and 3 fail and row 2 passes.
foreach(row RANGE 1 3)
    add_standard_run_test(lang-6.2.7-05-composite-vla-${row}
        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.2_concepts/6.2.7_composite_vla_${row}.c deferred)
endforeach()
# 6.6p6: `sizeof` of a VLA is not an integer constant expression. Entries are
# row:line:column:message; a case label's error carries no location.
foreach(entry IN ITEMS "1:7:20:${_sce_ice}" "2:::${_sce_case}" "3:11:16:${_sce_enum}")
    string(REGEX MATCH "^([0-9]+):([0-9]*):([0-9]*):(.*)$" _m "${entry}")
    set(row ${CMAKE_MATCH_1})
    if(CMAKE_MATCH_2)
        set(_re "6\\.5\\.3\\.4_sizeof_vla_not_ice\\.c:${CMAKE_MATCH_2}:${CMAKE_MATCH_3}: error: ${CMAKE_MATCH_4}")
    else()
        set(_re "error: ${CMAKE_MATCH_4}")
    endif()
    add_test(
        NAME std-lang-6.5.3.4-04-sizeof-vla-not-ice-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.3.4_sizeof_vla_not_ice.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.3.4-04-sizeof-vla-not-ice-${row}.o
    )
    set_tests_properties(std-lang-6.5.3.4-04-sizeof-vla-not-ice-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_re}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #296: variably modified parameter types in prototypes, and `[*]` there.
add_standard_run_test(lang-6.7.6.3-04-vm-prototype ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.3_vm_prototype.c)
# #296: `[*]` outside a prototype that is not a definition (D7), the bounds of
# a variably modified parameter (D6), incompatible prototypes (D8). Entries are
# name:row:line:column:message; each row fails if a second error is reported.
# A `.` stands for the `;` of row 10's message, which CMake would split on.
set(_star "'\\[\\*\\]' is allowed only in a function prototype that is not a definition \\(C17 6\\.7\\.6\\.2p4, 6\\.7\\.6\\.3p12\\)")
foreach(entry IN ITEMS
        "lang-6.7.6.2-02-star-def-param:1:12:20:${_star}"
        "lang-6.7.6.2-02-star-def-param-inner:2:14:23:${_star}"
        "lang-6.7.6.2-02-star-def-param-pointer:3:16:23:${_star}"
        "lang-6.7.6.2-02-star-block-object:4:18:21:${_star}"
        "lang-6.7.6.2-02-star-block-pointer:5:20:26:${_star}"
        "lang-6.7.6.2-02-star-typedef:6:22:29:${_star}"
        "lang-6.7.6.2-02-star-sizeof:7:24:38:${_star}"
        "lang-6.7.6.2-02-star-cast:8:26:40:${_star}"
        "lang-6.7.6.2-02-star-sizeof-pointer:9:28:44:${_star}"
        "lang-6.7.6.2-02-static-star:10:30:28:expected an expression after 'static' in an array declarator. '\\[\\*\\]' cannot follow 'static' \\(C17 6\\.7\\.6p1\\)"
        "lang-6.7.6.2-02-param-bound-type:11:32:27:size of array has non-integer type \\(C17 6\\.7\\.6\\.2p1\\)"
        "lang-6.7.6.2-02-param-bound-undeclared:12:34:24:use of undeclared identifier 'nope'"
        "lang-6.7.6.3-04-vm-incompatible-pointer:13:37:6:incompatible declaration for 'f': type mismatch"
        "lang-6.7.6.3-04-vm-incompatible-inner:14:40:6:incompatible declaration for 'f': type mismatch"
        "lang-6.7.6.2-02-star-alignof:15:42:40:${_star}"
        "lang-6.7.6.2-02-star-alignas:16:44:28:${_star}"
        "lang-6.7.6.2-02-star-compound-literal:17:46:28:${_star}")
    string(REGEX MATCH "^([^:]+):([0-9]+):([0-9]+):([0-9]+):(.*)$" _m "${entry}")
    set(_name ${CMAKE_MATCH_1})
    add_test(
        NAME std-${_name}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${CMAKE_MATCH_2}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_star_param_constraints.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/${_name}.o
    )
    set_tests_properties(std-${_name} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.6\\.2_star_param_constraints\\.c:${CMAKE_MATCH_3}:${CMAKE_MATCH_4}: error: ${CMAKE_MATCH_5}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.7.2.2-block-enumerator-values         ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_values.c)
add_standard_run_test(lang-6.7.2.2-block-enumerator-scope          ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_scope.c)
add_standard_compile_fail(lang-6.7.2.2-block-enumerator-out-of-scope ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_out_of_scope.c)
add_standard_run_test(lang-6.7.2.2-block-enumerator-statement-start ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_statement_start.c)
# #267: a block-scope enumerator whose value is `sizeof expr`.
add_standard_run_test(lang-6.7.2.2-04-block-enumerator-sizeof ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_sizeof.c)
# #293: block-scope enumerator values that are integer constant expressions.
add_standard_run_test(lang-6.7.2.2-04-block-enumerator-ice-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_ice_controls.c)
# #293: a block-scope enumerator value that is not one is an error, as at file
# scope. Entries are row:line:column.
foreach(entry IN ITEMS "1:6:16" "2:8:16")
    string(REGEX MATCH "^([0-9]+):([0-9]+):([0-9]+)$" _m "${entry}")
    set(row ${CMAKE_MATCH_1})
    add_test(
        NAME std-lang-6.7.2.2-02-block-enumerator-not-ice-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.2.2_block_enumerator_not_ice.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.7.2.2-02-block-enumerator-not-ice-${row}.o
    )
    set_tests_properties(std-lang-6.7.2.2-02-block-enumerator-not-ice-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.7\\.2\\.2_block_enumerator_not_ice\\.c:${CMAKE_MATCH_2}:${CMAKE_MATCH_3}: error: ${_sce_enum}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.7.6.2-enum-param-shadowed-file        ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_enum_param_shadowed_file_scope.c)
add_standard_run_test(lang-6.7.6.2-enum-param-not-shadowed-file    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.6.2_enum_param_not_shadowed_file_scope.c)
# #299: __STDC_NO_VLA__ is not defined (6.10.8.3p1), in both modes.
add_standard_static_assert(lang-6.10.8.3-no-vla-undefined-free   ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.8.3_no_vla_undefined.c)
add_standard_run_test(lang-6.10.8.3-no-vla-undefined-hosted      ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.8.3_no_vla_undefined.c)
# #179: __STDC_UTF_16__ / __STDC_UTF_32__ (6.10.8.2) in both modes; not redefinable (6.10.8p2).
add_standard_static_assert(lang-6.10.8.2-utf-macros-free         ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.8.2_utf_macros.c)
add_standard_run_test(lang-6.10.8.2-utf-macros-hosted            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.8.2_utf_macros.c)
add_standard_compile_fail(lang-6.10.8-redefine-utf16             ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.8_redefine_utf16.c)
add_standard_compile_fail(lang-6.10.8-undef-utf32                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.10_preprocessing/6.10.8_undef_utf32.c)
add_standard_compile_fail(lang-6.7.10-sassert-zero    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/static_assert_zero.c)
add_standard_compile_fail(lang-6.7.10-sassert-nonconst ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/static_assert_nonconst.c)
# 6.7.3p10 — a qualifier in the declaration-specifiers qualifies the type the
# specifiers *name*, so it reaches a function type only through a typedef-name
# (issue #118). Catalog row LANG-6.7.3-07 covers both halves of the paragraph;
# these two pin its function half in both directions — a qualified *return*
# type must compile, a qualified *function* type must not — so the diagnostic
# cannot be narrowed into being switched off without a test noticing.
add_standard_compile_fail(lang-6.7.3-qualified-fn-type ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_qualified_function_type.c)
# #119: the same rule at block scope, with the typedef-name declared inside the
# block — the case that needs typedef resolution to see block scope at all.
add_standard_compile_fail(lang-6.7.3-qualified-fn-type-block ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_qualified_function_type_block.c)
add_standard_run_test(lang-6.7.3-qualified-return     ${CMAKE_CURRENT_SOURCE_DIR}/language/6.7_declarations/6.7.3_qualified_return_type.c)
# 6.8 statements
add_standard_compile_fail(lang-6.8.1-case-outside     ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/case_outside_switch.c)
add_standard_compile_fail(lang-6.8.4.2-dup-case       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/dup_case_label.c)
# #178: duplicates are detected after conversion to the controlling type.
add_standard_compile_fail(lang-6.8.4.2-dup-case-converted ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/dup_case_after_conversion.c)
add_standard_compile_fail(lang-6.8.4.2-dup-default    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/dup_default_label.c)
add_standard_compile_fail(lang-6.8.6.1-goto-undef     ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/goto_undefined_label.c)
# #275: a goto into a switch body is lowered (6.8.6.1p1); this was a
# compile-fail row while it was rejected, and now runs (exit 0).
add_standard_run_test(lang-6.8.6.1-goto-switch    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/goto_into_switch.c)
# #275: goto into a case's statement, between case labels, into the middle of
# a case, into a loop under a case, into default, backward from after the
# switch, and into Duff's device. Each row compiles, links and runs, and passes
# when it exits 0 (the value C17 gives). The controls already worked.
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 7)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.8.6.1-05-goto-into-switch-${row}.wasm)
        add_test(
            NAME std-lang-6.8.6.1-05-goto-into-switch-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.1_goto_into_switch.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.8.6.1-05-goto-into-switch-${row} PROPERTIES
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
add_standard_run_test(lang-6.8.6.1-05-goto-into-switch-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.1_goto_into_switch_controls.c)
# #278: a goto to a label before a switch's first case label (rows 1-3).
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 3)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.8.6.1-05-goto-before-first-case-${row}.wasm)
        add_test(
            NAME std-lang-6.8.6.1-05-goto-before-first-case-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.1_goto_before_first_case.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.8.6.1-05-goto-before-first-case-${row} PROPERTIES
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
add_standard_run_test(lang-6.8.6.1-05-goto-before-first-case-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.1_goto_before_first_case_controls.c)
# #276: a declaration in a switch body after a case label (rows 1, 2, 5) and
# before the first case label (rows 3, 4).
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 5)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.8.4.2-05-switch-body-declarations-${row}.wasm)
        add_test(
            NAME std-lang-6.8.4.2-05-switch-body-declarations-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.4.2_switch_body_declarations.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.8.4.2-05-switch-body-declarations-${row} PROPERTIES
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
add_standard_run_test(lang-6.8.4.2-05-switch-body-declarations-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.4.2_switch_body_declarations_controls.c)
# #297: a goto into the scope of a VLA (6.8.6.1p1), and a switch reaching a
# case/default label inside one (6.8.4.2p2), are errors: at the `goto`, or at
# the label's keyword, once per offending jump. Positions are host cc's
# -pedantic-errors. Each row passes only on its own error; row 10 has two
# gotos and needs both errors, in order, and fails on a third. Rows 8 and 9
# of the draft are the controls, a run test.
add_standard_run_test(lang-6.8.6.1-05-vla-scope-controls ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.1_jump_into_vla_scope_controls.c)
set(_vla_jump_goto "error: jump into scope of identifier with variably modified type")
set(_vla_jump_switch "error: switch jumps into scope of identifier with variably modified type")
# #295: rows 13 and 14 enter the scope of a pointer to a VLA, row 15 of a VM
# typedef; both are variably modified but allocate nothing.
set(_vla_jump_rows 1 2 3 4 5 6 7 10 11 12 13 14 15)
set(_vla_jump_pos 12:5 16:12 18:5 22:28 24:38 26:5 29:17 31:5 34:5 37:34 40:5 43:31 45:5)
foreach(row IN LISTS _vla_jump_rows)
    list(FIND _vla_jump_rows ${row} _idx)
    list(GET _vla_jump_pos ${_idx} _pos)
    if(row EQUAL 4 OR row EQUAL 5 OR row EQUAL 14)
        set(_name std-lang-6.8.4.2-06-vla-switch-${row})
        set(_pass "jump_into_vla_scope\\.c:${_pos}: ${_vla_jump_switch}")
        set(_fail "error:.*error:")
    elseif(row EQUAL 10)
        set(_name std-lang-6.8.6.1-02-vla-goto-${row})
        set(_pass "jump_into_vla_scope\\.c:31:5: ${_vla_jump_goto}.*jump_into_vla_scope\\.c:31:13: ${_vla_jump_goto}")
        set(_fail "error:.*error:.*error:")
    else()
        set(_name std-lang-6.8.6.1-02-vla-goto-${row})
        set(_pass "jump_into_vla_scope\\.c:${_pos}: ${_vla_jump_goto}")
        set(_fail "error:.*error:")
    endif()
    add_test(
        NAME ${_name}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/6.8.6.1_jump_into_vla_scope.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.8.6.1-vla-jump-${row}.wasm
    )
    set_tests_properties(${_name} PROPERTIES
        PASS_REGULAR_EXPRESSION "${_pass}"
        FAIL_REGULAR_EXPRESSION "${_fail}"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_compile_fail(lang-6.8.6.2-continue       ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/continue_outside_loop.c)
add_standard_compile_fail(lang-6.8.6.3-break          ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/break_outside.c)
add_standard_compile_fail(lang-6.8.6.4-return-void    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/return_value_in_void.c)
add_standard_compile_fail(lang-6.8.6.4-bare-return    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.8_statements/bare_return_nonvoid.c)
# 6.9 external definitions
add_standard_compile_fail(lang-6.9.1-redefine-func    ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/redefine_function.c)
# #324: a function definition whose function type comes from a typedef
# (6.9.1p2). Entries are row:line:column; each row fails on a second error.
set(_g2 "function definition declares 'g' with a typedef of function type. the declarator must have a parameter list \\(C17 6\\.9\\.1p2\\)")
foreach(entry IN ITEMS "1:7:10" "2:10:3")
    string(REGEX MATCH "^([0-9]+):([0-9]+):([0-9]+)$" _m "${entry}")
    add_test(
        NAME std-lang-6.9.1-02-typedef-function-definition-${CMAKE_MATCH_1}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -c -DROW=${CMAKE_MATCH_1}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/6.9.1_typedef_function_definition.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.9.1-02-typedef-function-definition-${CMAKE_MATCH_1}.o
    )
    set_tests_properties(std-lang-6.9.1-02-typedef-function-definition-${CMAKE_MATCH_1} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.9\\.1_typedef_function_definition\\.c:${CMAKE_MATCH_2}:${CMAKE_MATCH_3}: error: ${_g2}"
        FAIL_REGULAR_EXPRESSION "error:.*error:"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
# #296: variably modified parameters in definitions; their bounds are
# evaluated on entry (6.9.1p10). A bound not greater than zero, other than a
# parameter's outermost one, or a parameter type past 2^60 bytes traps.
add_standard_run_test(lang-6.9.1-05-vm-param ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/6.9.1_vm_param.c)
if(WASMVM_EXECUTABLE)
    foreach(row RANGE 1 3)
        set(_out ${CMAKE_CURRENT_BINARY_DIR}/lang-6.9.1-05-vm-param-trap-${row}.wasm)
        add_test(
            NAME std-lang-6.9.1-05-vm-param-trap-${row}
            COMMAND ${CMAKE_COMMAND} -E env sh -c
                "$<TARGET_FILE:wvmcc> -isystem '${RUNTIME_INCDIR}' -DROW=${row} '${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/6.9.1_vm_param_trap.c' -L '${RUNTIME_LIBDIR}' -lc -o '${_out}' && '${WASMVM_EXECUTABLE}' '${_out}'"
        )
        set_tests_properties(std-lang-6.9.1-05-vm-param-trap-${row} PROPERTIES
            PASS_REGULAR_EXPRESSION "lang-6\\.9\\.1-05-vm-param-trap-${row}\\.wasm: unreachable"
            LABELS "standard;run;status-supported" TIMEOUT 15)
    endforeach()
endif()
add_standard_compile_fail(lang-6.9-internal-undef     ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/internal_linkage_undefined.c)
# #220: an `extern` object used but defined nowhere is an undefined reference
# at link time (rows 1-3; row 4's only use is in a function nothing calls,
# which host cc's linker rejects too). An unused one needs no definition even
# when the program uses the shadow stack, and one defined in another TU links.
foreach(row RANGE 1 4)
    add_test(
        NAME std-lang-6.9-02-extern-object-undefined-${row}
        COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/extern_object_used_undefined.c
                -L ${RUNTIME_LIBDIR} -lc
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.9-02-extern-object-undefined-${row}.wasm
    )
    set_tests_properties(std-lang-6.9-02-extern-object-undefined-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "undefined reference to 'env\\.nodef'"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_test(
    NAME std-lang-6.9-02-extern-object-two-tu-link
    COMMAND $<TARGET_FILE:wvmcc> -isystem ${RUNTIME_INCDIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/extern_object_two_tu_use.c
            ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/extern_object_two_tu_def.c
            -L ${RUNTIME_LIBDIR} -lc
            -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.9-02-extern-object-two-tu-link.wasm
)
set_tests_properties(std-lang-6.9-02-extern-object-two-tu-link PROPERTIES
    FAIL_REGULAR_EXPRESSION "error"
    LABELS "standard;status-supported" TIMEOUT 30)
add_standard_run_test(lang-6.9-03-unused-extern-object-stack ${CMAKE_CURRENT_SOURCE_DIR}/language/6.9_external/unused_extern_object_with_stack.c)

# #176: the float and long double forms of the 7.12 functions. math_fl_decls
# binds each of the 105 to a pointer of its C17 type and links them;
# math_fl_values checks results (float forms against host-derived values,
# long double forms against the double functions), FP_ILOGB0/FP_ILOGBNAN and errno.
add_standard_run_test(libc-math-fl-decls ${CMAKE_CURRENT_SOURCE_DIR}/libc/math/math_fl_decls.c)
add_standard_run_test(libc-math-fl-values ${CMAKE_CURRENT_SOURCE_DIR}/libc/math/math_fl_values.c)

# #177: generic selection (6.5.1.1p3) — association chosen by type, including a
# member access in a _Static_assert; #277: also a controlling expression of
# pointer type there (an object, a cast and a member). The controlling
# expression is not evaluated.
add_standard_static_assert(lang-6.5.1.1-01 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1.1_generic_selection.c)
# #277 (LANG-6.7.10-02): in a _Static_assert, a generic selection whose
# selected association is not an integer constant expression is still
# rejected, for a pointer (row 1) and an int (row 2) controlling expression.
# Entries are row:line; the message and line are matched, not the column.
foreach(entry "1:7" "2:9")
    string(REPLACE ":" ";" _parts "${entry}")
    list(GET _parts 0 row)
    list(GET _parts 1 line)
    add_test(
        NAME std-lang-6.5.1.1-01-nonconstant-${row}
        COMMAND $<TARGET_FILE:wvmcc> -ffreestanding -isystem ${RUNTIME_INCDIR} -DROW=${row}
                ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1.1_generic_static_assert_nonconstant.c
                -o ${CMAKE_CURRENT_BINARY_DIR}/lang-6.5.1.1-01-nonconstant-${row}.wasm
    )
    set_tests_properties(std-lang-6.5.1.1-01-nonconstant-${row} PROPERTIES
        PASS_REGULAR_EXPRESSION "6\\.5\\.1\\.1_generic_static_assert_nonconstant\\.c:${line}:[0-9]+: error: _Static_assert requires an integer constant expression"
        LABELS "standard;compile-fail;status-supported" TIMEOUT 30)
endforeach()
add_standard_run_test(lang-6.5.1.1-03 ${CMAKE_CURRENT_SOURCE_DIR}/language/6.5_expressions/6.5.1.1_generic_not_evaluated.c)

# --- Generated scaffold (full catalog materialization) ---
# Each tests/standard/scaffold/<clause>.cmake registers the standard-conformance
# tests for one clause/header group via the helpers above, passing the catalog
# Status as the label arg. Tests assert the STANDARD; partial/deferred areas are
# expected to FAIL (a conformance signal), filterable by `status-*` labels.
file(GLOB _std_scaffold ${CMAKE_CURRENT_SOURCE_DIR}/scaffold/*.cmake)
foreach(_sc ${_std_scaffold})
    include(${_sc})
endforeach()
