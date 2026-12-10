// Lightweight AST node definitions for the parser (C17 M0 subset)
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <variant>
#include <optional>
#include "../common.hpp"
#include "Token.hpp"

namespace wvmcc::parser {

using wvmcc::SourcePos;
using wvmcc::SourceSpan;

struct Node {
    SourceSpan span;
    virtual ~Node() = default;
};

using NodePtr = std::shared_ptr<Node>;

// Forward declarations
struct TranslationUnit;
struct ExternalDecl;
struct FunctionDef;
struct Declaration;
struct Declarator;
struct Parameter;
struct TypeNode;
struct StructOrUnionSpecifier;
struct Expr;
struct Stmt;
struct BlockItem;

using TranslationUnitPtr = std::shared_ptr<TranslationUnit>;
using ExternalDeclPtr      = std::shared_ptr<ExternalDecl>;
using FunctionDefPtr      = std::shared_ptr<FunctionDef>;
using DeclarationPtr      = std::shared_ptr<Declaration>;
using DeclaratorPtr       = std::shared_ptr<Declarator>;
using TypeNodePtr         = std::shared_ptr<TypeNode>;
using ExprPtr             = std::shared_ptr<Expr>;
using StmtPtr             = std::shared_ptr<Stmt>;
using BlockItemPtr        = std::shared_ptr<BlockItem>;

// forward declare initializer-related nodes so Declaration can reference them
struct Initializer;
using InitializerPtr = std::shared_ptr<Initializer>;

// Translation unit: list of external declarations
struct TranslationUnit : Node {
    std::vector<ExternalDeclPtr> externals;
    // #333: every memory index named by a `wvmcc_memspace(N)` struct or union
    // definition in this TU, in first-seen order. A claim for N declares
    // memory N for the TU, the way a __builtin_wvmcc_memory_grow(N, ...) call
    // does.
    std::vector<uint8_t> memspaceClaims;
};

// Bitmask-based specifier flags for compact representation and fast tests
enum class StorageClass : uint32_t { None = 0, Typedef = 1u<<0, Extern = 1u<<1, Static = 1u<<2, Auto = 1u<<3, Register = 1u<<4, ThreadLocal = 1u<<5 };
enum class TypeQualifier : uint32_t { None = 0, Const = 1u<<0, Volatile = 1u<<1, Restrict = 1u<<2, Atomic = 1u<<3 };
enum class FunctionSpecifier : uint32_t { None = 0, Inline = 1u<<0, NoReturn = 1u<<1 };

inline StorageClass operator|(StorageClass a, StorageClass b) { return static_cast<StorageClass>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b)); }
inline StorageClass& operator|=(StorageClass &a, StorageClass b) { a = a | b; return a; }
inline bool hasStorage(StorageClass flags, StorageClass bit) { return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(bit)) != 0; }

inline TypeQualifier operator|(TypeQualifier a, TypeQualifier b) { return static_cast<TypeQualifier>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b)); }
inline TypeQualifier& operator|=(TypeQualifier &a, TypeQualifier b) { a = a | b; return a; }
inline bool hasTypeQual(TypeQualifier flags, TypeQualifier bit) { return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(bit)) != 0; }

inline FunctionSpecifier operator|(FunctionSpecifier a, FunctionSpecifier b) { return static_cast<FunctionSpecifier>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b)); }
inline FunctionSpecifier& operator|=(FunctionSpecifier &a, FunctionSpecifier b) { a = a | b; return a; }
inline bool hasFuncSpec(FunctionSpecifier flags, FunctionSpecifier bit) { return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(bit)) != 0; }

struct DeclarationSpecifiers {
    StorageClass storageFlags{StorageClass::None};
    // Simple type-specifier tokens (keywords like 'int', 'long', 'unsigned')
    enum class SimpleTypeSpecifier : uint32_t {
        None = 0,
        Void,
        Char,
        Short,
        Int,
        Long,
        Float,
        Double,
        Signed,
        Unsigned,
        Bool,
        Complex,
        Imaginary
    };
    // Aggregate representation for type-specifiers (simple keyword sequences,
    // struct/union specifiers, typedef-names, or other combined forms).
    struct TypeSpecifier {
        enum class Kind { Simple, StructOrUnion, Enum, TypedefName, Atomic, Other } kind{Kind::Other};
        std::vector<SimpleTypeSpecifier> simple; // used when Kind==Simple
        std::shared_ptr<StructOrUnionSpecifier> su; // used when Kind==StructOrUnion
        // enum specifier (used when Kind==Enum)
        struct EnumSpecifier;
        std::shared_ptr<EnumSpecifier> en;
        // atomic type wrapper: represents `_Atomic(type)` form. If present,
        // `atomicInner` holds the inner declaration-specifiers describing the
        // wrapped type.
        std::shared_ptr<DeclarationSpecifiers> atomicInner;
        std::string text; // textual fallback (typedef-name or other combined form)
        // For a typedef-name: the typedef declaration it denotes where it is
        // written, at block or file scope, recorded by the semantic pass while
        // that scope is open. The name is resolved through it, not through the
        // scopes open where the type is used: codegen resolves it after the
        // block's scope is gone (#295), and a member or a typedef's body is
        // used where a block-scope typedef of the same name may hide it (#302).
        // Null when the name has not been bound.
        std::shared_ptr<Declaration> typedefDecl;
        // #320 A20: Kind::Simple standing for a scalar typedef-name the parser
        // resolved (typedef_simple): the qualifiers that typedef carries,
        // `const` for `typedef const int CI;`.
        TypeQualifier typedefQual{TypeQualifier::None};
        // #336: Kind::Simple standing for a scalar typedef-name that carries a
        // wvmcc_memspace(N) claim (`typedef uint64_t __attribute__((
        // wvmcc_memspace(4))) W;`, or a typedef of such a name). nullopt = no
        // claim.
        std::optional<uint8_t> typedefMemspace;
    };

    std::vector<TypeSpecifier> typeSpecifiers;
    TypeQualifier typeQualFlags{TypeQualifier::None};
    FunctionSpecifier funcSpecFlags{FunctionSpecifier::None};
    std::vector<std::string> alignSpec; // alignment specifiers may contain expressions
    std::vector<ExprPtr> alignExprs; // parsed alignment expressions from _Alignas(...)
    // #254: the first `restrict` among these specifiers, where a diagnostic
    // about it is reported.
    std::optional<SourceSpan> restrictSpan;

    bool empty() const {
        return storageFlags == StorageClass::None && typeSpecifiers.empty() && typeQualFlags == TypeQualifier::None && funcSpecFlags == FunctionSpecifier::None && alignSpec.empty() && alignExprs.empty();
    }

    void addStorage(StorageClass s) { storageFlags |= s; }
    void addTypeQual(TypeQualifier q) { typeQualFlags |= q; }
    void addFuncSpec(FunctionSpecifier f) { funcSpecFlags |= f; }

    bool hasStorage(StorageClass s) const { return wvmcc::parser::hasStorage(storageFlags, s); }
    bool hasTypeQual(TypeQualifier q) const { return wvmcc::parser::hasTypeQual(typeQualFlags, q); }
    bool hasFuncSpec(FunctionSpecifier f) const { return wvmcc::parser::hasFuncSpec(funcSpecFlags, f); }

    // Note: formatting/printing helpers moved to ASTPrinter.
};

// Declarator with optional bit-field width used inside struct/union members
struct StructDeclarator {
    DeclaratorPtr declarator; // may be null for anonymous bit-field or unnamed member
    std::optional<ExprPtr> bitfieldWidth;
};

// A struct/union member (a declaration with possibly multiple declarators)
struct StructMember {
    DeclarationSpecifiers specifiers;
    std::vector<StructDeclarator> declarators; // empty means unnamed/anonymous declaration
    // #252: the first token of the member declaration (its specifiers), where
    // an error on an unnamed bit-field is reported, as host cc.
    std::optional<SourceSpan> span;
    // #328: the parser's sequence number when this member was parsed (0 =
    // unknown), compared with StructOrUnionSpecifier::completedSeq to tell
    // whether the member's struct/union type was complete at that point.
    uint32_t parseSeq{0};
};

// Minimal holder for struct-or-union specifiers (name + whether body present).
struct StructOrUnionSpecifier {
    enum class Kind { Struct, Union } kind{Kind::Struct};
    std::optional<std::string> name;
    bool hasBody{false};
    std::vector<StructMember> members;
    // #328: the parser's sequence number when the body was completed (0 =
    // unknown). The parser completes a forward-declared tag in place, so
    // hasBody alone cannot say whether the type was complete earlier in the TU.
    uint32_t completedSeq{0};
    // #333: `struct __attribute__((wvmcc_memspace(N))) tag { ... }` claims that
    // every object of this type lives in linear memory N (0..14), so an access
    // through a pointer to it skips the run-time tag dispatch. nullopt = no
    // claim (#337: 0 is a claim for mem[0]). Set on the definition, and copied
    // into the specifier every reference to the tag shares.
    std::optional<uint8_t> memspace;
};

// Minimal holder for enum specifiers (name + whether body present + enumerators).
struct DeclarationSpecifiers::TypeSpecifier::EnumSpecifier {
    std::optional<std::string> name;
    bool hasBody{false};
    struct Enumerator {
        std::string name;
        std::optional<ExprPtr> value; // optional constant-expression
        // #267: for an enumerator declared inside a function, the integer
        // literals the parser folded its uses to (its value, computed while
        // parsing). The parser cannot size `sizeof expr`, so the semantic pass
        // recomputes the value and rewrites these. #255: at file scope too.
        std::shared_ptr<std::vector<ExprPtr>> foldedUses;
    };
    std::vector<Enumerator> enumerators;
};

// ExternalDecl is either a function definition or a declaration
struct ExternalDecl : Node {
    // External declaration may be a function definition, a declaration, or
    // a static assertion (C 6.7.10). Static assertions are represented as
    // a small AST node so semantic checks can evaluate them with TU context.
    struct StaticAssert;
    using StaticAssertPtr = std::shared_ptr<StaticAssert>;

    std::variant<FunctionDefPtr, DeclarationPtr, StaticAssertPtr> decl;
};

// Static assertion node for `_Static_assert(constant-expression, string-literal);`
struct ExternalDecl::StaticAssert : Node {
    ExprPtr expr; // constant-expression
    ExprPtr message; // string-literal expression
};

// Basic type node (placeholder, to be expanded by semantic phase)
struct TypeNode : Node {
    enum class Kind { Builtin, Pointer, Array, Function, Struct, Union, Enum, Qualified } kind;
    // Structured type representation
    // Builtin: list of simple tokens (e.g., int, unsigned) or textual fallback
    std::vector<DeclarationSpecifiers::SimpleTypeSpecifier> simple;
    std::string text; // textual fallback (typedef-name or other)
    // Struct/Union/Enum
    std::shared_ptr<StructOrUnionSpecifier> su;
    // #320 A20: the type qualifiers of a Builtin/Struct/Union/Enum node, from
    // its declaration specifiers (`const int` -> Const). A pointer layer keeps
    // its own in ptrQual. Read only by the 6.5.16.1p1 qualifier check.
    TypeQualifier qual{TypeQualifier::None};
    // #336: a Builtin node for a scalar typedef claimed with
    // wvmcc_memspace(N): every object of the type lives in memory N, so an
    // access through a pointer to it skips the tag dispatch. Not part of type
    // identity: `W *` and `uint64_t *` convert silently both ways.
    std::optional<uint8_t> memspace;

    // Pointer
    std::shared_ptr<TypeNode> pointee;
    TypeQualifier ptrQual{TypeQualifier::None};

    // Array
    std::shared_ptr<TypeNode> element;
    std::optional<ExprPtr> sizeExpr;
    bool arrayIsStatic{false};
    bool arrayIsStar{false};
    TypeQualifier arrayQual{TypeQualifier::None};

    // Function
    std::vector<std::shared_ptr<TypeNode>> params;
    bool hasParamTypeList{false};
    bool isVariadic{false};
    // For function type, returnType is represented by nesting: function -> pointee? use element/pointee as appropriate
};

// Defined before Declarator: Declarator::FunctionInfo holds
// std::vector<Parameter> by value, and Declarator's implicitly-defined
// (virtual, via Node) destructor is required at the end of the class
// definition — Parameter must be complete there (clang rejects the
// forward-declared form; see the GitHub CI clang builds).
struct Parameter {
    DeclarationSpecifiers specifiers;          // full type specifiers for this param
    std::optional<std::string> typeSpec;       // legacy string hint (may be empty)
    DeclaratorPtr declarator;
    std::optional<ExprPtr> defaultValue;
};

// Declarators (identifier, pointer, array, function)
struct Declarator : Node {
    struct Id { std::string name; } id;
    // nested declarator form (for pointers/arrays/functions)
    std::optional<DeclaratorPtr> inner;

    enum class Kind { Identifier, Pointer, Array, Function, Nested } kind{Kind::Identifier};

    // Pointer-specific info
    TypeQualifier ptrQual{TypeQualifier::None};
    // #254: the `*` of this pointer layer, where a diagnostic about the layer
    // (a restrict pointer to a function type) is reported. Kept apart from
    // `span`, which the parser sets to the whole declarator's start on its
    // outermost layer. #296: on an array layer, the `*` of `[*]`.
    std::optional<SourceSpan> starSpan;
    // #240: the declared identifier, when Kind==Identifier. `span` is
    // overwritten with the declarator's first token on the outermost layer,
    // which for `*p` is the `*`.
    std::optional<SourceSpan> nameSpan;

    // Array-specific info
    struct ArrayInfo {
        std::optional<ExprPtr> size; // optional assignment-expression
        bool isStatic{false};
        bool isStar{false}; // means '[ * ]'
        TypeQualifier qual{TypeQualifier::None};
    } array;

    // Function-specific info
    struct FunctionInfo {
        std::vector<Parameter> params; // parameter-type-list
        bool hasParamTypeList{false};
        bool isVariadic{false};        // trailing `...` present
        std::vector<std::string> identifierList; // identifier-list (old K&R style)
    } function;
};

// GCC-style attribute specifier: __attribute__((name, name(args...), ...))
// Unknown attribute names are silently retained so codegen / later passes can
// inspect them. String arguments are stored decoded (no surrounding quotes).
struct GnuAttribute {
    std::string name;
    std::vector<std::string> stringArgs;
    std::vector<long long> intArgs;   // integer-constant args, e.g. wvmcc_memidx(2)
};

// Declaration: specifiers + declarator + optional initializer
struct Declaration : Node {
    DeclarationSpecifiers specifiers; // storage-class, type-specifiers, qualifiers
    DeclaratorPtr declarator;
    std::optional<InitializerPtr> initializer;
    std::vector<GnuAttribute> gnuAttributes;
};

// Function definition: specifiers + declarator + params + body
struct FunctionDef : Node {
    DeclarationSpecifiers specifiers;
    DeclaratorPtr declarator; // name and type
    std::vector<Parameter> params;
    bool isVariadic{false}; // copied from declarator->function.isVariadic
    std::vector<BlockItemPtr> body; // compound-stmt flattened for now
    std::vector<GnuAttribute> gnuAttributes;
};

// Expressions
struct Expr : Node {
    enum class Kind { Ident, Integer, Float, Char, String, Unary, PostfixUnary, Binary, Ternary, Call, Member, Index, Cast, Sizeof, AlignOf, CompoundLiteral, GenericSelection } kind;
    // #219: from the outermost `(` to its `)` when the expression is written in
    // parentheses. `span` stays the expression's own; a diagnostic about the
    // operand as a whole uses this one, as host cc does.
    std::optional<SourceSpan> parenSpan{};
};

struct IdentifierExpr : Expr { std::string name; };
struct IntegerLiteral : Expr {
    std::int64_t value;
    std::string raw;
    // True when the literal has unsigned type (u/U suffix, or — per 6.4.4.1p5 —
    // its value exceeds the largest signed type that could hold it). Threaded
    // through to the constant-expression evaluator so comparisons / division /
    // shifts of full-width unsigned constants use unsigned semantics.
    bool isUnsigned{false};
    // Integer-conversion rank of the literal's resolved type (l/L → long,
    // ll/LL → long long, or a value too large for a narrower candidate). Carried
    // so type-sensitive constant contexts — notably `_Generic` selection — see
    // the literal's real type (`0L` is `long`, not `int`). 6.4.4.1p5.
    bool isLong{false};
    bool isLongLong{false};
};
// #168: `value` holds the literal's code units as little-endian bytes, without
// the terminating null: UTF-8 for an unprefixed or u8 literal (elemSize 1),
// UTF-16 for u (2), UTF-32 for U and L (4). `prefix` is 0, 'u', 'U' or 'L'
// (u8 is 0: its elements are char).
struct StringLiteral : Expr {
    std::string value;
    int elemSize = 1;
    char prefix = 0;
    size_t elementCount() const { return value.size() / (size_t)elemSize; }
    // Element i (i == elementCount() is the terminating null) as its type's
    // value: char is signed in wvmcc, char16_t/char32_t unsigned, wchar_t int.
    long long element(size_t i) const {
        if (i >= elementCount()) return 0;
        unsigned long long v = 0;
        for (int k = 0; k < elemSize; ++k)
            v |= (unsigned long long)(unsigned char)value[i * elemSize + k] << (8 * k);
        if (prefix == 0) return (long long)(signed char)(unsigned char)v;
        if (prefix == 'L') return (long long)(std::int32_t)(std::uint32_t)v;
        return (long long)v;
    }
};
// `value` is an unprefixed constant's int value. #168: `prefix` is 0, 'u', 'U' or 'L'; a
// prefixed constant's value is `wvalue`, of type char16_t, char32_t or wchar_t.
struct CharLiteral : Expr {
    std::int32_t value; // #292: an unprefixed constant's int value (multi-byte constants are packed)
    char prefix = 0;
    std::uint32_t wvalue = 0;
};
// #168: the type of a literal's element / character constant for a prefix:
// char (plain string element; a plain character constant is int), char16_t
// (unsigned short), char32_t (unsigned int) and wchar_t (int).
inline std::vector<DeclarationSpecifiers::SimpleTypeSpecifier> literalElementSpecs(char prefix) {
    using S = DeclarationSpecifiers::SimpleTypeSpecifier;
    switch (prefix) {
    case 'u': return {S::Unsigned, S::Short};
    case 'U': return {S::Unsigned, S::Int};
    case 'L': return {S::Int};
    default:  return {S::Char};
    }
}
struct FloatLiteral : Expr {
    double value;
    std::string raw;
    bool isFloat{false}; // true → f32 (suffix f/F); false → f64 (suffix L or none)
};

struct UnaryExpr : Expr {
    std::string op;
    ExprPtr rhs;
};

struct PostfixUnaryExpr : Expr {
    enum class Op { Inc, Dec } op; // increment or decrement
    ExprPtr base;
    // #239: the `++`/`--` token; a diagnostic about the operator itself (a
    // non-lvalue operand) is located there, as host cc does. `span` stays the
    // operand's.
    SourceSpan opSpan{};
};

// #254: a type-name as written: its specifiers, the qualifiers and `*` of each
// leading pointer, and a parenthesized abstract declarator (`(*)(int)`). The
// TypeNode the parser builds for a type-name keeps neither the qualifiers of
// its pointers nor a function type behind them; Semantic reads this instead
// (6.7.3p2: a pointer to a function type shall not be restrict-qualified).
struct TypeNameDecl {
    // #332: the type name's first token, where a diagnostic about the type
    // name as a whole (a missing type specifier) is reported.
    std::optional<SourceSpan> span;
    DeclarationSpecifiers specs;
    std::vector<std::pair<TypeQualifier, SourceSpan>> leadingPointers;
    DeclaratorPtr absDecl;
    // #324: the `[n]` suffixes after absDecl (the sizeof and parenthesized
    // forms keep them outside it), so Semantic can visit their bounds.
    std::vector<ExprPtr> arrayDims;
};

struct CastExpr : Expr {
    TypeNodePtr type;
    ExprPtr expr;
    std::shared_ptr<TypeNameDecl> typeName;   // #254
};

struct SizeofExpr : Expr {
    std::optional<TypeNodePtr> type; // if present, sizeof(type)
    ExprPtr expr; // if type not present, sizeof expr
    // Raw type-specifiers for the `sizeof(type-name)` form. Preferred over
    // `type` by codegen: lets it resolve struct tags / typedef-names to the
    // complete type via Semantic::canonicalTypeRepr (the `type` field only
    // ever held a placeholder for the type-name form).
    std::optional<DeclarationSpecifiers> typeSpecs;
    std::shared_ptr<TypeNameDecl> typeName;   // #254: the `sizeof(type-name)` form
    // #246: the value of `sizeof expr` in a file-scope initializer, computed
    // by the semantic pass (which can type the operand); ConstExprEvaluator
    // returns it when set. Unset elsewhere.
    std::optional<long long> constValue;
};

struct AlignOfExpr : Expr {
    TypeNodePtr type;
    std::string typeText; // textual representation of the type inside _Alignof
    // Raw type-specifiers for `_Alignof(type-name)` (see SizeofExpr::typeSpecs).
    std::optional<DeclarationSpecifiers> typeSpecs;
    // `_Alignof(expression)` operand: not C17, so the parser reports an error
    // when it sets this (#258); the node is kept only for error recovery.
    // Mutually exclusive with the type-name forms above.
    ExprPtr expr;
    std::shared_ptr<TypeNameDecl> typeName;   // #263: the type-name form, as written
};

struct CompoundLiteral : Expr {
    TypeNodePtr type;
    InitializerPtr init;
    std::shared_ptr<TypeNameDecl> typeName;   // #254
    // #259: the `(` of the type name; a diagnostic about the literal as a
    // whole is located there, as host cc does. `span` stays the list's.
    SourceSpan lparenSpan{};
};

struct GenericAssociation {
    bool isDefault{false};
    TypeNodePtr type; // null for default
    ExprPtr expr;
    // #263: the association's type-name as written (null for default). With a
    // parenthesized abstract declarator, Semantic replaces `type` (which folds
    // it into one pointer) with the type it names.
    std::shared_ptr<TypeNameDecl> typeName;
    // #295: where the type-name starts, for a diagnostic the semantic pass
    // reports once the typedef-names are resolved.
    std::optional<SourceSpan> typeSpan;
};

struct GenericSelectionExpr : Expr {
    ExprPtr controlling;
    std::vector<GenericAssociation> assocs;
};

struct BinaryExpr : Expr {
    std::string op;
    ExprPtr lhs;
    ExprPtr rhs;
    // #259: the operator token; a diagnostic about the operation as a whole
    // is located there, as host cc does. `span` stays lhs-to-rhs.
    SourceSpan opSpan{};
};

struct TernaryExpr : Expr {
    ExprPtr cond;
    ExprPtr thenExpr;
    ExprPtr elseExpr;
};

struct CallExpr : Expr {
    ExprPtr callee;
    std::vector<ExprPtr> args;
    // For __builtin_va_arg(ap, T): T is parsed as a type-name and stored here.
    // Null for all other calls.
    TypeNodePtr vaArgType;
    // #322: for __builtin_wvmcc_memory_size / _grow, the memory index as the
    // semantic pass computed it (it resolves enumeration constants, with
    // scope); code generation uses it. Unset elsewhere.
    std::optional<long long> memoryIndex;
};

struct MemberExpr : Expr {
    ExprPtr base; std::string member; bool isArrow = false;
    // #270: the member name; a diagnostic about the member's value is located
    // there, as host cc does. `span` starts at the base.
    SourceSpan memberSpan{};
};

struct IndexExpr : Expr {
    ExprPtr base; ExprPtr index;
    // #239: the `[` token; a diagnostic about the subscript as a whole (neither
    // operand a pointer) is located there, as host cc does. `span` starts at
    // the base.
    SourceSpan bracketSpan{};
};

// Statements and block items
struct Stmt : Node {
    enum class Kind { Expr, Compound, If, Switch, Case, Default, While, DoWhile, For, Return, Break, Continue, Goto, Label, Empty } kind;
};

struct ExprStmt : Stmt { ExprPtr expr; };

struct CompoundStmt : Stmt { std::vector<BlockItemPtr> items; };

struct IfStmt : Stmt { ExprPtr cond; StmtPtr thenStmt; std::optional<StmtPtr> elseStmt; };

struct WhileStmt : Stmt { ExprPtr cond; StmtPtr body; };

// `init` is clause-1: empty, one expression statement, or the declarations of
// one declaration, one per declarator (`int i = 0, j = 5`), in order (#174 c).
struct ForStmt : Stmt { std::vector<BlockItemPtr> init; std::optional<ExprPtr> cond; std::optional<ExprPtr> step; StmtPtr body; };

struct ReturnStmt : Stmt { std::optional<ExprPtr> value; };

struct DoWhileStmt : Stmt { StmtPtr body; ExprPtr cond; };

struct BreakStmt : Stmt {};

struct ContinueStmt : Stmt {};

struct GotoStmt : Stmt { std::string label; };

struct SwitchStmt : Stmt { ExprPtr cond; StmtPtr body; };

// keywordSpan: the `case` / `default` keyword (#297); span is the value /
// the sub-statement, as the duplicate-label diagnostics use it.
struct CaseStmt : Stmt { ExprPtr value; StmtPtr stmt; SourceSpan keywordSpan{}; };

struct DefaultStmt : Stmt { StmtPtr stmt; SourceSpan keywordSpan{}; };

struct LabelStmt : Stmt { std::string name; StmtPtr stmt; };

struct BlockItem : Node {
    // either a declaration, a statement, or a _Static_assert (C17 §6.8.2)
    std::variant<DeclarationPtr, StmtPtr, ExternalDecl::StaticAssertPtr> item;
};

// Designators used in designated initializers (e.g., [3], .member)
struct Designator {
    enum class Kind { Index, Member } kind{Kind::Index};
    std::optional<ExprPtr> index; // used when Kind==Index
    std::string member;           // used when Kind==Member
    SourceSpan span;              // the `[` or `.` that starts it (#195, #214)
    SourceSpan nameSpan;          // the member name, when Kind==Member (#209)
};

// #197: an anonymous struct/union member has no name, so a source designator
// cannot select it. When Semantic's normalizeBraceElision rewrites a static
// initializer into its fully braced form, it names such a member by
// its position among the members (anonymous ones counted as one each), as
// "#anon:<position>". No identifier has this form, so it cannot clash with a
// member name. Member lookups that see a rewritten initializer accept it.
inline std::string anonymousMemberDesignatorName(size_t position) {
    return "#anon:" + std::to_string(position);
}
inline std::optional<size_t> anonymousMemberDesignatorPosition(const std::string &name) {
    static const std::string prefix = "#anon:";
    if (name.size() <= prefix.size() || name.compare(0, prefix.size(), prefix) != 0)
        return std::nullopt;
    size_t position = 0;
    for (size_t i = prefix.size(); i < name.size(); ++i) {
        if (name[i] < '0' || name[i] > '9') return std::nullopt;
        position = position * 10 + (size_t)(name[i] - '0');
    }
    return position;
}

// An initializer clause: optional list of designators followed by an initializer
struct Initializer; // forward
using InitializerPtr = std::shared_ptr<Initializer>;

struct InitClause {
    std::vector<Designator> designators;
    InitializerPtr init; // nested initializer or expression
};

// Initializer: either an assignment-expression (Expr) or a braced initializer-list
struct Initializer : Node {
    enum class Kind { Expr, List } kind{Kind::Expr};
    ExprPtr expr; // valid when kind==Expr
    std::vector<InitClause> clauses; // valid when kind==List
    bool trailingComma{false};
};

// Simple symbol placeholder to be filled by semantic phase
struct SymbolRef {
    std::string name;
    int id = -1;
};

} // namespace wvmcc::parser

// Small factory helpers to reduce repetitive std::make_shared<T>() usage
// Usage:
//   auto id = make_ast<IdentifierExpr>();
//   auto lit = make_ast<IntegerLiteral>();
//   auto node_with_span = make_ast_with_span<FunctionDef>(span);
namespace wvmcc::parser {

template<typename T, typename... Args>
inline std::shared_ptr<T> make_ast(Args&&... args) {
    return std::make_shared<T>(std::forward<Args>(args)...);
}

inline std::shared_ptr<Node> make_node() {
    return std::make_shared<Node>();
}

// Create an AST node and set its SourceSpan in one call
template<typename T>
inline std::shared_ptr<T> make_ast_with_span(const SourceSpan &span) {
    auto p = std::make_shared<T>();
    p->span = span;
    return p;
}

} // namespace wvmcc::parser
