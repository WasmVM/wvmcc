#pragma once

#include "AST.hpp"

namespace wvmcc::parser {

class ASTVisitor {
public:
    virtual ~ASTVisitor() = default;
    // convenience aliases for node pointer types
    using IdentifierExprPtr = std::shared_ptr<IdentifierExpr>;

    // Entry point
    void traverseTranslationUnit(const TranslationUnitPtr &tu);

    void traverseExternalDecl(const ExternalDeclPtr &ext);

    void traverseFunction(const FunctionDefPtr &f);

    void traverseDeclaration(const DeclarationPtr &d);

    void traverseInit(const InitializerPtr &in);

    void traverseStmt(const StmtPtr &s);

    void traverseExpr(const ExprPtr &e);

    // Report a full (top-level) expression: invokes onExpr once, then recurses.
    void traverseFullExpr(const ExprPtr &e);

protected:
    // callback hooks
    virtual void onIdent(const IdentifierExprPtr &/*id*/) {}
    // Called for every call expression, before its callee and arguments.
    virtual void onCall(const std::shared_ptr<CallExpr> &/*call*/) {}
    // Called once for every compound literal, before its initializer (#226).
    virtual void onCompoundLiteral(const std::shared_ptr<CompoundLiteral> &/*cl*/) {}
    // #254: called for the type-name of every cast, `sizeof(type-name)` and
    // compound literal, as written (TypeNameDecl), before its operand; #263:
    // also of `_Alignof(type-name)` and of each `_Generic` association.
    virtual void onTypeName(const std::shared_ptr<TypeNameDecl> &/*tn*/) {}
    virtual void onFunctionDef(const FunctionDefPtr &/*f*/) {}
    // static assertion hook: called for `_Static_assert` externals
    virtual void onStaticAssert(const ExternalDecl::StaticAssertPtr &/*sa*/) {}
    // called when entering/exiting a function body
    virtual void onEnterFunction(const FunctionDefPtr &/*f*/) {}
    virtual void onExitFunction(const FunctionDefPtr &/*f*/) {}
    virtual void onDeclaration(const DeclarationPtr &/*d*/) {}
    // Called once for each *full* expression encountered in an evaluated
    // context (expression statement, controlling expression, return value,
    // initializer expression, etc.). Subexpressions are NOT reported here —
    // the hook receives the top of the expression tree so a consumer can run a
    // single recursive type/constraint analysis per full expression without
    // duplicating diagnostics. Default: no-op.
    virtual void onExpr(const ExprPtr &/*e*/) {}
    // Called once for each statement as traverseStmt visits it (before its
    // sub-statements/expressions), so a consumer can apply statement-level
    // constraints (controlling-expression type, for-clause storage class).
    // Default: no-op.
    virtual void onStmt(const StmtPtr &/*s*/) {}
    // Called when entering/exiting a block (compound-statement) scope. Lets a
    // consumer track block-scope symbol tables for redefinition diagnostics.
    virtual void onEnterBlock() {}
    virtual void onExitBlock() {}

    // Nonzero while traverseExpr is inside the operand of a `sizeof` (an
    // `_Alignof` operand is a type-name and is never descended into). The
    // operand is unevaluated, so 6.9p3's "used in an expression" exception —
    // and anything else that turns on whether an identifier is actually read —
    // must consult this rather than treat every visited identifier as a use.
    int sizeofOperandDepth = 0;
};

} // namespace wvmcc::parser
