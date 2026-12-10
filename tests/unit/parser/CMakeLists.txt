# Lexer tests

add_executable(wvmcc-lexer-keyword-test lexer_keyword_test.cpp)
target_link_libraries(wvmcc-lexer-keyword-test PRIVATE wvmcc_core)
add_test(NAME lexer-keyword COMMAND wvmcc-lexer-keyword-test)

add_executable(wvmcc-lexer-identifier-test lexer_identifier_test.cpp)
target_link_libraries(wvmcc-lexer-identifier-test PRIVATE wvmcc_core)
add_test(NAME lexer-identifier COMMAND wvmcc-lexer-identifier-test)

add_executable(wvmcc-lexer-punctuator-test lexer_punctuator_test.cpp)
target_link_libraries(wvmcc-lexer-punctuator-test PRIVATE wvmcc_core)
add_test(NAME lexer-punctuator COMMAND wvmcc-lexer-punctuator-test)

add_executable(wvmcc-lexer-integer-test lexer_integer_test.cpp)
target_link_libraries(wvmcc-lexer-integer-test PRIVATE wvmcc_core)
add_test(NAME lexer-integer COMMAND wvmcc-lexer-integer-test)

add_executable(wvmcc-lexer-floating-test lexer_floating_test.cpp)
target_link_libraries(wvmcc-lexer-floating-test PRIVATE wvmcc_core)
add_test(NAME lexer-floating COMMAND wvmcc-lexer-floating-test)

add_executable(wvmcc-lexer-char-test lexer_char_test.cpp)
target_link_libraries(wvmcc-lexer-char-test PRIVATE wvmcc_core)
add_test(NAME lexer-char COMMAND wvmcc-lexer-char-test)

# Parser tests

add_executable(wvmcc-parser-translation-unit-test translation_unit_test.cpp)
target_link_libraries(wvmcc-parser-translation-unit-test PRIVATE wvmcc_core)
add_test(NAME parser-translation-unit COMMAND wvmcc-parser-translation-unit-test)

add_executable(wvmcc-parser-struct-union-test struct_union_test.cpp)
target_link_libraries(wvmcc-parser-struct-union-test PRIVATE wvmcc_core)
add_test(NAME parser-struct-union COMMAND wvmcc-parser-struct-union-test)

add_executable(wvmcc-parser-type-spec-test type_specifiers_test.cpp)
target_link_libraries(wvmcc-parser-type-spec-test PRIVATE wvmcc_core)
add_test(NAME parser-type-spec COMMAND wvmcc-parser-type-spec-test)

add_executable(wvmcc-parser-declarator-test declarator_test.cpp)
target_link_libraries(wvmcc-parser-declarator-test PRIVATE wvmcc_core)
add_test(NAME parser-declarator COMMAND wvmcc-parser-declarator-test)

add_executable(wvmcc-parser-initializer-test initializer_test.cpp)
target_link_libraries(wvmcc-parser-initializer-test PRIVATE wvmcc_core)
add_test(NAME parser-initializer COMMAND wvmcc-parser-initializer-test)

add_executable(wvmcc-parser-expressions-test expressions_test.cpp)
target_link_libraries(wvmcc-parser-expressions-test PRIVATE wvmcc_core)
add_test(NAME parser-expressions COMMAND wvmcc-parser-expressions-test)

add_executable(wvmcc-parser-statements-test statements_test.cpp)
target_link_libraries(wvmcc-parser-statements-test PRIVATE wvmcc_core)
add_test(NAME parser-statements COMMAND wvmcc-parser-statements-test)

add_executable(wvmcc-parser-static-assert-test static_assert_test.cpp)
target_link_libraries(wvmcc-parser-static-assert-test PRIVATE wvmcc_core)
add_test(NAME parser-static-assert COMMAND wvmcc-parser-static-assert-test)

# Regression: parser must not hang on the #92 constructs (timeout backstops a
# reintroduced infinite loop).
add_executable(wvmcc-parser-no-hang-test parser_no_hang_test.cpp)
target_link_libraries(wvmcc-parser-no-hang-test PRIVATE wvmcc_core)
add_test(NAME parser-no-hang COMMAND wvmcc-parser-no-hang-test)
set_tests_properties(parser-no-hang PROPERTIES TIMEOUT 30)

add_executable(wvmcc-parser-gnu-attribute-test gnu_attribute_test.cpp)
target_link_libraries(wvmcc-parser-gnu-attribute-test PRIVATE wvmcc_core)
add_test(NAME parser-gnu-attribute COMMAND wvmcc-parser-gnu-attribute-test)

# #154: an attribute between declaration specifiers is diagnosed at the
# attribute, not as an unexpected type token.
add_executable(wvmcc-parser-gnu-attribute-position-test gnu_attribute_position_test.cpp)
target_link_libraries(wvmcc-parser-gnu-attribute-position-test PRIVATE wvmcc_core)
add_test(NAME parser-gnu-attribute-position COMMAND wvmcc-parser-gnu-attribute-position-test)

# Semantic tests

add_executable(wvmcc-sema-external-decl-test sema_external_decl_test.cpp)
target_link_libraries(wvmcc-sema-external-decl-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-external-decl COMMAND wvmcc-sema-external-decl-test)
# #173: block-scope enumerators and the "no external definition" warning.
add_executable(wvmcc-sema-block-enumerator-use-test sema_block_enumerator_use_test.cpp)
target_link_libraries(wvmcc-sema-block-enumerator-use-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-block-enumerator-use COMMAND wvmcc-sema-block-enumerator-use-test)

add_executable(wvmcc-sema-decl-compat-test sema_decl_compat_test.cpp)
target_link_libraries(wvmcc-sema-decl-compat-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-decl-compat COMMAND wvmcc-sema-decl-compat-test)

add_executable(wvmcc-sema-thread-local-test sema_thread_local_test.cpp)
target_link_libraries(wvmcc-sema-thread-local-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-thread-local COMMAND wvmcc-sema-thread-local-test)

add_executable(wvmcc-sema-storage-block-test sema_storage_class_block_test.cpp)
target_link_libraries(wvmcc-sema-storage-block-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-storage-block COMMAND wvmcc-sema-storage-block-test)

add_executable(wvmcc-sema-struct-union-test sema_struct_union_test.cpp)
target_link_libraries(wvmcc-sema-struct-union-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-struct-union COMMAND wvmcc-sema-struct-union-test)

add_executable(wvmcc-sema-enum-test sema_enum_test.cpp)
target_link_libraries(wvmcc-sema-enum-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-enum COMMAND wvmcc-sema-enum-test)

add_executable(wvmcc-sema-atomic-test sema_atomic_test.cpp)
target_link_libraries(wvmcc-sema-atomic-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-atomic COMMAND wvmcc-sema-atomic-test)

add_executable(wvmcc-sema-inline-test sema_inline_test.cpp)
target_link_libraries(wvmcc-sema-inline-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-inline COMMAND wvmcc-sema-inline-test)

add_executable(wvmcc-sema-typedef-decl-test sema_typedef_declarator_test.cpp)
target_link_libraries(wvmcc-sema-typedef-decl-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-typedef-decl COMMAND wvmcc-sema-typedef-decl-test)

add_executable(wvmcc-sema-qualifiers-test sema_qualifiers_test.cpp)
target_link_libraries(wvmcc-sema-qualifiers-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-qualifiers COMMAND wvmcc-sema-qualifiers-test)

add_executable(wvmcc-sema-restrict-test sema_restrict_test.cpp)
target_link_libraries(wvmcc-sema-restrict-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-restrict COMMAND wvmcc-sema-restrict-test)

add_executable(wvmcc-sema-alignas-test sema_alignas_test.cpp)
target_link_libraries(wvmcc-sema-alignas-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-alignas COMMAND wvmcc-sema-alignas-test)

add_executable(wvmcc-sema-initialization-test sema_initialization_test.cpp)
target_link_libraries(wvmcc-sema-initialization-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-initialization COMMAND wvmcc-sema-initialization-test)

add_executable(wvmcc-sema-static-assert-test sema_static_assert_test.cpp)
target_link_libraries(wvmcc-sema-static-assert-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-static-assert COMMAND wvmcc-sema-static-assert-test)

add_executable(wvmcc-sema-decl-constraints-test sema_decl_constraints_test.cpp)
target_link_libraries(wvmcc-sema-decl-constraints-test PRIVATE wvmcc_core)
add_test(NAME parser-sema-decl-constraints COMMAND wvmcc-sema-decl-constraints-test)
