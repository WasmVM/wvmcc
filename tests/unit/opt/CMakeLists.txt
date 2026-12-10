# #310: the rewriting walker's positions, contexts, type trees and slots.
add_executable(wvmcc-opt-ast-rewriter-test ast_rewriter_test.cpp)
target_link_libraries(wvmcc-opt-ast-rewriter-test PRIVATE wvmcc_core)
add_test(NAME opt-ast-rewriter COMMAND wvmcc-opt-ast-rewriter-test)
set_tests_properties(opt-ast-rewriter PROPERTIES TIMEOUT 30)

# #310: the pass manager's order and repeat-while-changed loop.
add_executable(wvmcc-opt-pass-manager-test pass_manager_test.cpp)
target_link_libraries(wvmcc-opt-pass-manager-test PRIVATE wvmcc_core)
add_test(NAME opt-pass-manager COMMAND wvmcc-opt-pass-manager-test)

# #315: the "can control enter this statement other than at its start" query.
add_executable(wvmcc-opt-ast-queries-test ast_queries_test.cpp)
target_link_libraries(wvmcc-opt-ast-queries-test PRIVATE wvmcc_core)
add_test(NAME opt-ast-queries COMMAND wvmcc-opt-ast-queries-test)

# #311: the constant folding pass.
add_executable(wvmcc-opt-constant-folding-test constant_folding_test.cpp)
target_link_libraries(wvmcc-opt-constant-folding-test PRIVATE wvmcc_core)
add_test(NAME opt-constant-folding COMMAND wvmcc-opt-constant-folding-test)

# #314: unused static function removal.
add_executable(wvmcc-opt-unused-static-functions-test unused_static_functions_test.cpp)
target_link_libraries(wvmcc-opt-unused-static-functions-test PRIVATE wvmcc_core)
add_test(NAME opt-unused-static-functions COMMAND wvmcc-opt-unused-static-functions-test)

# #312: dead branch elimination: removed branches, and branches kept because
# control can enter them other than through the condition.
add_executable(wvmcc-opt-dead-branch-test dead_branch_elimination_test.cpp)
target_link_libraries(wvmcc-opt-dead-branch-test PRIVATE wvmcc_core)
add_test(NAME opt-dead-branch COMMAND wvmcc-opt-dead-branch-test)

# #313: the unreachable code elimination pass.
add_executable(wvmcc-opt-unreachable-code-test unreachable_code_test.cpp)
target_link_libraries(wvmcc-opt-unreachable-code-test PRIVATE wvmcc_core)
add_test(NAME opt-unreachable-code COMMAND wvmcc-opt-unreachable-code-test)
