// #310: a walker over every expression and statement position of a
// translation unit that lets a subclass replace the node in each position.
#pragma once

#include <unordered_set>
#include "../parser/AST.hpp"

namespace wvmcc::opt {

class AstRewriter {
public:
    // What a position is, for a pass to decide whether it may change it.
    enum class Context {
        // Evaluated when the program runs.
        Evaluated,
        // Not evaluated: the operand of `sizeof` / `_Alignof` and the
        // controlling expression of `_Generic`, with everything below them.
        Unevaluated,
        // Must be a constant expression: a `case` label, a bit-field width, an
        // enumerator value, `_Alignas`, `_Static_assert`, a designator index,
        // and the initializer of an object with static or thread storage
        // duration, with everything below them.
        Constant,
        // An array bound, in a declarator or in a type tree. It is a constant
        // unless the array is a VLA, whose bound is evaluated when the program
        // runs.
        ArrayBound,
    };

    virtual ~AstRewriter() = default;

    // Visits every position of `tu` once per slot that holds it. A node that
    // two slots point to (an array bound held by both a declarator and a type
    // tree, a parameter held by both a function definition and its
    // declarator) is visited once per slot, so each slot can be rewritten.
    void walk(parser::TranslationUnit &tu);

protected:
    // Called for every expression position after the positions below it.
    // Assigning to `slot` replaces the expression there; the replacement is
    // not walked.
    virtual void rewriteExpr(parser::ExprPtr & /*slot*/, Context /*ctx*/) {}
    // Called for every statement after the statements and expressions below
    // it. Assigning to `slot` replaces the statement; the replacement is not
    // walked.
    virtual void rewriteStmt(parser::StmtPtr & /*slot*/) {}

    // Whether to walk type trees (TypeNode): the types of casts, `sizeof` /
    // `_Alignof` type names, compound literals, `_Generic` associations and
    // `__builtin_va_arg`. A type tree can be shared with other positions and
    // with Semantic's caches, so a change made in one is seen through all of
    // them. On by default.
    bool visitTypeTrees_ = true;

private:
    void walkExternal(parser::ExternalDecl &ext);
    void walkFunction(parser::FunctionDef &f);
    void walkDeclaration(parser::Declaration &d, bool fileScope);
    void walkBlockItem(parser::BlockItem &bi);
    void walkStaticAssert(parser::ExternalDecl::StaticAssert &sa);
    void walkStmt(parser::StmtPtr &slot);
    void walkExpr(parser::ExprPtr &slot, Context ctx);
    void walkInit(parser::Initializer &in, Context ctx);
    void walkSpecifiers(parser::DeclarationSpecifiers &s);
    void walkStructSpec(parser::StructOrUnionSpecifier &su);
    void walkDeclarator(parser::Declarator &d);
    void walkParameter(parser::Parameter &p);
    void walkTypeName(parser::TypeNameDecl &tn);
    void walkType(parser::TypeNodePtr &t);

    // Type trees and struct / union / enum specifiers can be shared and can
    // refer back to themselves (`struct N { struct N *next; }`); each is
    // walked once per walk().
    std::unordered_set<const void *> seen_;
};

} // namespace wvmcc::opt
