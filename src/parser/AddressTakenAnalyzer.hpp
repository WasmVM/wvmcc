#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "AST.hpp"

namespace wvmcc::parser {

// Which objects in one function need a shadow-stack slot in mem[1] because
// their address is taken. Everything else can stay in a Wasm local.
//
// The answer is per *object*, not per name (#122): a function may declare
// several `i`s in sibling blocks and take the address of only one of them.
// Objects are identified by the AST node that declares them — a Declaration
// for a block-scope object, an index into FunctionDef::params for a parameter.
struct AddressTakenResult {
    std::unordered_set<const wvmcc::parser::Declaration*> decls;
    std::unordered_set<std::size_t> params;
    // Names an `&x` referred to that resolved to nothing the analyzer tracks:
    // a file-scope object, a function, or an object introduced by a construct
    // the walker does not model. Consumers must treat a declaration whose name
    // is in here as address-taken too. This is the pre-#122 name-keyed
    // behaviour kept as a floor, so anything unmodelled degrades to spilling
    // too much (slow but correct) rather than too little (#123: silently wrong
    // code, because `&x` then emits x's *value* as the address).
    std::unordered_set<std::string> unresolvedNames;

    bool empty() const {
        return decls.empty() && params.empty() && unresolvedNames.empty();
    }
};

class AddressTakenAnalyzer {
public:
    AddressTakenResult analyze(const wvmcc::parser::FunctionDefPtr& funcDef);

private:
    // What a name is currently bound to. `decl == nullptr` means a parameter,
    // named by `paramIndex`.
    struct Binding {
        const wvmcc::parser::Declaration* decl = nullptr;
        std::size_t paramIndex = 0;
    };

    std::vector<std::unordered_map<std::string, Binding>> scopes_;
    AddressTakenResult result_;

    void pushScope();
    void popScope();
    void declare(const std::string& name, Binding binding);
    // Resolve `name` in the innermost scope that binds it and record the object
    // it names; falls back to `unresolvedNames` when nothing binds it.
    void markAddressTaken(const std::string& name);

    void walkItems(const std::vector<wvmcc::parser::BlockItemPtr>& items);
    void walkItem(const wvmcc::parser::BlockItemPtr& item);
    void walkStmt(const wvmcc::parser::StmtPtr& stmt);
    void walkExpr(const wvmcc::parser::ExprPtr& expr);
    // Walk an initializer of either kind: an Expr initializer's expression, or
    // every clause of a List initializer, recursively. This is what lets
    // `struct S s = { &v, 7 };` mark v as address-taken.
    void walkInitializer(const wvmcc::parser::InitializerPtr& init);
};

} // namespace wvmcc::parser
