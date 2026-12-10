// Small integer constant-expression evaluator used by the parser diagnostics
#pragma once

#include "AST.hpp"
#include <optional>
#include <functional>

namespace wvmcc::parser {

class ConstExprEvaluator {
public:
    // Evaluate expression to integer value; returns std::nullopt if not an integer constant.
    static std::optional<long long> evalIntegerConstantExpr(const ExprPtr &e);
    // #280: the value of an arithmetic constant expression of integer type
    // (6.6p8), for an initializer. Wider than evalIntegerConstantExpr only in
    // that floating operands may be compared (`1.0 < 2.0`); nullopt otherwise.
    static std::optional<long long> foldIntegerArithmeticConstant(const ExprPtr &e);
    // #321: whether the integer constant expression's type is unsigned
    // (nullopt when it is not an integer constant expression).
    static std::optional<bool> integerConstantExprIsUnsigned(const ExprPtr &e);
    // Test whether expression is an integer constant expression.
    static bool isIntegerConstantExpr(const ExprPtr &e) { return evalIntegerConstantExpr(e).has_value(); }

    // #81: A type resolver lets `sizeof`/`_Alignof` of a *declared object* (or
    // member / array element) evaluate, which the standalone parser-time
    // evaluator cannot do — it has no symbol table. The semantic pass supplies
    // one (backed by typeOfExpr) for the duration of a call. Returns the TypeNode
    // of an expression, or null if unknown. RAII set/clear via ResolverScope.
    using TypeResolver = std::function<TypeNodePtr(const ExprPtr &)>;
    // #81: `_Alignof(expr)` of a *named object* must report the object's
    // declared alignment (which may be raised by _Alignas), not just its type's
    // natural alignment. The semantic pass supplies a resolver returning that
    // value for an identifier operand (nullopt → fall back to type alignment).
    using AlignResolver = std::function<std::optional<long long>(const ExprPtr &)>;
    struct ResolverScope {
        explicit ResolverScope(TypeResolver r, AlignResolver a = nullptr);
        ~ResolverScope();
        ResolverScope(const ResolverScope &) = delete;
        ResolverScope &operator=(const ResolverScope &) = delete;
    };
    // #322: an enumeration constant the parser left as a name (a file-scope
    // enumerator used in a function body) has a value only with scope, which
    // the semantic pass has. The resolver returns the value of an identifier
    // operand that names an enumeration constant, or nullopt. Unlike
    // ResolverScope, scopes nest: each restores the one it replaced.
    using ValueResolver = std::function<std::optional<long long>(const ExprPtr &)>;
    struct ValueResolverScope {
        explicit ValueResolverScope(ValueResolver r);
        ~ValueResolverScope();
        ValueResolverScope(const ValueResolverScope &) = delete;
        ValueResolverScope &operator=(const ValueResolverScope &) = delete;
    private:
        ValueResolver fn_;
        ValueResolver *prev_;
    };

    // #81: True if `e` contains a `sizeof`/`_Alignof` applied to an *expression*
    // operand (not a type-name and not a string literal) — i.e. a form whose
    // value the parser-time evaluator cannot determine without a symbol table,
    // so the static-assert check should defer it to semantic analysis rather
    // than reject it as a non-constant expression.
    static bool dependsOnUnresolvedSizeof(const ExprPtr &e);

    // #90 gap 6: byte offset of `member` within struct/union type `structType`
    // (a complete Struct/Union TypeNode), using the same sequential natural-
    // alignment layout as the size computation. Returns nullopt if the type is
    // incomplete, the member is absent, or a bit-field/typedef-named member
    // makes the layout non-self-computable here. Backs `__builtin_offsetof`.
    static std::optional<long long> structMemberOffset(const TypeNodePtr &structType,
                                                       const std::string &member);

    // #169: the strictest alignment requested by the `_Alignas` specifiers of a
    // declaration (6.7.5p6, p7), 0 when there is none (an explicit
    // `_Alignas(0)` has no effect). Shared by the translation-time layout and
    // by codegen, so both see the same value.
    static long long declaredAlignment(const DeclarationSpecifiers &specs);

    // #173: a variably modified type is supported only where docs/spec.md
    // says so (#293-#299); the callers reject it elsewhere.
    // Finds the first array layer of `d` whose bound is `[*]` or not an
    // integer constant expression. Outside a parameter every such layer
    // counts (D1). In a parameter (`isParam`) the outermost array layer is
    // exempt, since adjustment to a pointer (6.7.6.3p7) removes it; every
    // other layer counts (D2). `inParam` tells which rule found the layer.
    // #296: the parameters of a function declarator reached through `d` are
    // not looked into: a parameter's type does not make `d`'s type variably
    // modified, and in a prototype a variable bound is treated as `[*]`
    // (6.7.6.2p5). A definition's own parameters are checked by the caller.
    struct VMLayer { DeclaratorPtr layer; bool inParam{false}; };
    // The diagnostic for a variably modified type wvmcc does not support
    // (shared by parser and Semantic).
    static constexpr const char *kVMTypeNotSupported =
        "variably modified type is not supported here";
    static std::optional<VMLayer> findVariablyModifiedLayer(const DeclaratorPtr &d, bool isParam = false);
    // #296 (D7): the first `[*]` layer of `d`'s own derivation chain, not
    // looking into the parameters of a function declarator it reaches; null
    // when there is none. `[*]` is allowed only in a function prototype that
    // is not a definition (6.7.6.2p4, 6.7.6.3p12).
    static DeclaratorPtr findStarLayer(const DeclaratorPtr &d);
    static constexpr const char *kStarOutsidePrototype =
        "'[*]' is allowed only in a function prototype that is not a definition "
        "(C17 6.7.6.2p4, 6.7.6.3p12)";
    // #293, #295: whether `d` declares a variable length array: the outermost
    // derivation of the declared type is an array, a bound in the leading run
    // of array layers is not an integer constant expression, and no layer is
    // `[*]` (`int a[n]`, `int a[n][m]`, `int a[3][m]`, `int *a[n]`,
    // `int (*a[n])[m]`). A function layer's parameters do not count (#296).
    static bool isBlockScopeVLA(const DeclaratorPtr &d);
    // #293, #295: the same shape for a type name's trailing abstract array
    // bounds (`int[n]`, `int[n][m]`, `int[3][m]`), with no parenthesized
    // abstract declarator.
    static bool isBlockScopeVLATypeName(const std::vector<ExprPtr> &dims, const DeclaratorPtr &absDecl);
    // #295: on a resolved type. A VLA type (6.7.6.2p4) is an array whose bound
    // is present and not an integer constant expression, or whose element type
    // is a VLA type (`int[3][n]`). A variably modified type is a VLA type or a
    // type derived from one through pointer and array layers (`int (*)[n]`,
    // `int (*[2])[n]`); a function type's parameters do not count.
    static bool hasVariableBound(const TypeNodePtr &t);
    static bool isVlaType(const TypeNodePtr &t);
    static bool isVmType(const TypeNodePtr &t);
};

} // namespace wvmcc::parser
