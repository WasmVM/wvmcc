// Minimal recursive-descent parser to build TranslationUnit from tokens
#pragma once

#include "AST.hpp"
#include "Token.hpp"
#include "Lexer.hpp"
#include <vector>
#include <unordered_map>
#include <string>
#include "../common.hpp"
#include <optional>

namespace wvmcc::parser {

class Parser {
public:
    explicit Parser(Lexer &lexer);
    TranslationUnitPtr parseTranslationUnit();
    const std::vector<wvmcc::Diagnostic>& getDiagnostics() const { return diagnostics; }
    // Non-const access for passes (semantic checks) to append diagnostics
    std::vector<wvmcc::Diagnostic>& getDiagnosticsRef() { return diagnostics; }
    // Resolved enumeration-constant values (name -> int value), collected during
    // parsing. Codegen uses this to resolve an enum constant referenced in a
    // runtime expression inside a function body — where the parser cannot fold
    // it (a local may shadow it), so it is left as an identifier for scope-aware
    // resolution after symbol-table lookup fails (6.2.1/6.7.2.2).
    const std::unordered_map<std::string, long long>& getEnumConstants() const { return enum_constants; }

private:
    Lexer &lex;

    
    bool acceptPunct(const std::string &p);

    // collect consecutive keyword specifiers (e.g., 'static', 'int')
    // DeclarationSpecifiers is defined in AST.hpp and reused here
    DeclarationSpecifiers parseDeclarationSpecifiers();
    // parse a struct/union/enum specifier including member list when present
    DeclarationSpecifiers::TypeSpecifier parseStructOrUnionSpecifier();
    // parse an enum specifier including enumerator list when present
    DeclarationSpecifiers::TypeSpecifier parseEnumSpecifier();
    // parse the list of struct-declarations inside a struct/union body
    std::vector<StructMember> parseStructDeclarationList();
    // #203: the input ended inside braces (compound statement, struct/union
    // or enum body, initializer list): "expected '}'" at the end of input.
    void diagnoseMissingCloseBrace();
    // #217: where a diagnostic about the current position goes: the next
    // token, or the end of input (located as host cc does, #203) when the
    // input has ended.
    std::optional<wvmcc::SourceSpan> spanHere();
    // #217: consume the closing `)` or `]` `p`. If it is not next, report
    // "expected ')'" / "expected ']'" at spanHere(), consume nothing and
    // return false.
    bool expectClose(const std::string& p);
    // parse a single struct-declarator (optional declarator and optional bit-field width)
    StructDeclarator parseStructDeclarator();

    // Parse a `_Static_assert ( constant-expression , string-literal ) ;`
    // declaration, assuming the `_Static_assert` keyword is the next token.
    // Consumes through the trailing `;`, evaluates the controlling expression
    // (emitting the appropriate diagnostic), and returns the built node — or
    // nullptr if the opening `(` was missing (after error recovery to `;`).
    // Shared by the external-declaration, block-item, and struct-member paths.
    std::shared_ptr<ExternalDecl::StaticAssert> parseStaticAssertNode();

    // parse declarators (identifier, pointer, array, function)
    // #324: `paramListFirst` — an abstract declarator whose first `(` opens a
    // parameter list (6.7.7p2), as in `int(void)`, not a nested declarator.
    DeclaratorPtr parseDeclarator(bool paramListFirst = false);
    // parse one or more `__attribute__((...))` specifiers and return a flat
    // list of attributes. Returns an empty vector if no attribute specifier
    // follows. Unknown attribute names are kept; unsupported argument forms
    // are skipped.
    std::vector<GnuAttribute> parseGnuAttributeSpecifierList();
    // initializer parsing (assignment-expression or braced initializer-list)
    InitializerPtr parseInitializer();
    Designator parseDesignator();

    
    ExternalDeclPtr parseExternalDecl();
    FunctionDefPtr parseFunctionDef(const DeclarationSpecifiers& specs, const DeclaratorPtr &decl);
    DeclarationPtr parseDeclaration(const DeclarationSpecifiers& specs, const std::string &name);
    DeclarationPtr parseDeclaration(const DeclarationSpecifiers& specs, const DeclaratorPtr &decl);
    // Parse a full init-declarator-list (`d1 [= i1], d2 [= i2], …;`) given the
    // already-parsed first declarator. Returns one single-declarator
    // Declaration per init-declarator so downstream consumers stay unchanged.
    // Consumes the terminating ';'.
    std::vector<DeclarationPtr> parseInitDeclaratorList(const DeclarationSpecifiers& specs,
                                                        const DeclaratorPtr &first);

    // statements/expressions (very small subset)
    std::vector<BlockItemPtr> parseCompoundBody();
    StmtPtr parseStmt();
    ExprPtr parseAssignmentExpression();
    // C 'expression' includes the comma operator (lowest precedence)
    ExprPtr parseExpression();
    ExprPtr parsePrimary();
    ExprPtr parseUnaryExpression();
    ExprPtr parseConditionalExpression();
    ExprPtr parseLogicalOrExpression();
    ExprPtr parseLogicalAndExpression();
    ExprPtr parseInclusiveOrExpression();
    ExprPtr parseExclusiveOrExpression();
    ExprPtr parseAndExpression();
    ExprPtr parseEqualityExpression();
    ExprPtr parseRelationalExpression();
    ExprPtr parseShiftExpression();
    ExprPtr parseMultiplicativeExpression();
    ExprPtr parseAdditiveExpression();
    ExprPtr parseCastExpression();
    ExprPtr parsePostfixExpression();
    // Apply postfix operators to an already-parsed LHS (for label-vs-expr disambiguation).
    ExprPtr applyPostfixSuffix(ExprPtr lhs);
    // #219: close a parenthesized expression opened at `lparen`: consume the
    // `)` and record the parentheses on `inner` (the outermost pair wins).
    ExprPtr closeParenthesized(const ExprPtr &inner, const SourceSpan &lparen);
    
private:
    std::vector<wvmcc::Diagnostic> diagnostics{};
    // Extra file-scope declarations produced by a multi-declarator declaration
    // (`int a, b;`). parseExternalDecl returns the first and queues the rest
    // here; parseTranslationUnit drains this after each call.
    std::vector<ExternalDeclPtr> pendingExternals_{};
    // track internal linkage (static) definitions by name -> (span, has_definitive_definition)
    std::unordered_map<std::string, std::pair<SourceSpan, bool>> internal_definitions{};
    // known typedef names (updated when parsing typedef declarations)
    std::unordered_set<std::string> typedef_names{};
    // #324 (G2): typedef-names of a function type (`typedef int F(void);`, or
    // a bare `typedef F G;` of one), for the 6.9.1p2 definition check.
    std::unordered_set<std::string> function_typedefs{};
    // tag registry for struct/union names -> specifier (incomplete or complete)
    std::unordered_map<std::string, std::shared_ptr<StructOrUnionSpecifier>> tag_registry{};
    // blockDepth at which each registered tag was declared, so a redefinition
    // in an inner scope can be told apart from a same-scope duplicate (6.7.2.3).
    std::unordered_map<std::string, int> tag_registry_depth{};
    // tag registry for enum names -> specifier (incomplete or complete)
    std::unordered_map<std::string, std::shared_ptr<DeclarationSpecifiers::TypeSpecifier::EnumSpecifier>> enum_tag_registry{};
    // enumeration constant name -> value, so enum constants fold to integer
    // constants in constant expressions parsed before semantic analysis.
    // File-scope enumerators only (#173): this table outlives every block and
    // is what codegen resolves a leftover identifier against, so a block's
    // enumerators must not be in it (see block_enum_constants).
    std::unordered_map<std::string, long long> enum_constants{};
    // Enumerators declared inside a function that are visible at the current
    // point (#173). Saved and restored with scoped_enum_constants, and hidden
    // by the same declarations. Any use of one inside its scope is folded to
    // its value, so codegen never has to look it up; once the scope ends the
    // name is gone, and a later use is an undeclared identifier.
    std::unordered_map<std::string, long long> block_enum_constants{};
    // #267: for each name in block_enum_constants, the list its enumerator's
    // foldedUses points to; each literal a use is folded to is added to it.
    // Kept, saved and hidden together with block_enum_constants.
    std::unordered_map<std::string, std::shared_ptr<std::vector<ExprPtr>>> block_enum_uses{};
    // #255: the same for each name in enum_constants (a file-scope
    // enumerator): the semantic pass recomputes such an enumerator whose
    // value is `sizeof expr` and rewrites the literals listed here.
    std::unordered_map<std::string, std::shared_ptr<std::vector<ExprPtr>>> file_enum_uses{};
    // The enumeration constants visible at the current point under C's
    // scoping rules (#173): a block, a for statement, a parameter list and a
    // function body restore this on exit, and a name such a scope declares as
    // anything else (object, function, typedef, parameter) is removed for the
    // rest of that scope. Consulted only where scopedFoldActive() holds;
    // enum_constants above keeps its older, unscoped meaning everywhere else.
    std::unordered_map<std::string, long long> scoped_enum_constants{};
    // Nonzero while parsing an array declarator's or abstract declarator's
    // bound, or an enumerator's value. There an identifier naming a visible
    // enumeration constant is folded to its value (#173), so inside a
    // function `int a[N]` is an ordinary array, not a VLA, and
    // `enum { A = 2, B = A * 5 }` gives B the value 10.
    int scopedFoldDepth{0};
    struct ScopedFoldContext {
        Parser &p;
        explicit ScopedFoldContext(Parser &parser) : p(parser) { ++p.scopedFoldDepth; }
        ~ScopedFoldContext() { --p.scopedFoldDepth; }
    };
    // Nonzero while parsing a parameter-type-list. At file scope a parameter
    // may hide an enumeration constant (`int f(int N, int a[2][N])`), so the
    // scoped view is used there too (#173).
    int paramListDepth{0};
    // Whether an identifier is looked up in scoped_enum_constants: inside a
    // function, or in a parameter list, while scopedFoldDepth > 0.
    bool scopedFoldActive() const { return scopedFoldDepth > 0 && (blockDepth > 0 || paramListDepth > 0); }
    // Drop `name` from scoped_enum_constants: an inner-scope declaration of
    // the same ordinary identifier hides the enumeration constant.
    void hideEnumConstant(const std::string &name) { scoped_enum_constants.erase(name); block_enum_constants.erase(name); block_enum_uses.erase(name); }
    // Restores scoped_enum_constants and block_enum_constants when a scope
    // (block, for statement, parameter list, function body) ends.
    struct EnumScopeGuard {
        Parser &p;
        std::unordered_map<std::string, long long> saved;
        std::unordered_map<std::string, long long> savedBlock;
        std::unordered_map<std::string, std::shared_ptr<std::vector<ExprPtr>>> savedBlockUses;
        explicit EnumScopeGuard(Parser &parser)
            : p(parser), saved(parser.scoped_enum_constants), savedBlock(parser.block_enum_constants),
              savedBlockUses(parser.block_enum_uses) {}
        ~EnumScopeGuard() {
            p.scoped_enum_constants = std::move(saved);
            p.block_enum_constants = std::move(savedBlock);
            p.block_enum_uses = std::move(savedBlockUses);
        }
    };
    // typedef-name -> underlying simple-type specifiers, but only for typedefs
    // that name a plain scalar type (e.g. `typedef unsigned long size_t;`).
    // Lets such typedef-names resolve to their builtin type in constant
    // expressions (sizeof/_Alignof/casts/_Generic) parsed before semantics.
    std::unordered_map<std::string, std::vector<DeclarationSpecifiers::SimpleTypeSpecifier>> typedef_simple{};
    // #320 A20: the qualifiers of each typedef_simple entry, kept and erased
    // with it.
    std::unordered_map<std::string, TypeQualifier> typedef_simple_qual{};
    // #336: the wvmcc_memspace(N) claim of each typedef_simple entry that has
    // one, kept and erased with it.
    std::unordered_map<std::string, uint8_t> typedef_simple_memspace{};
    // #336: the claim the attributes of the declaration being parsed put on
    // the typedef-names it declares; recordTypedef applies it. Set only while
    // a typedef declaration with a valid wvmcc_memspace(N) is parsed.
    std::optional<uint8_t> pendingTypedefMemspace_;
    // #336: the wvmcc_memspace(N) among a declaration's attributes, reported
    // at `at` unless it is a typedef (its range is checked here). `present`
    // is false when there is none.
    struct MemspaceAttr { bool present{false}; std::optional<uint8_t> value; };
    MemspaceAttr declarationMemspace(const std::vector<GnuAttribute> &attrs, const DeclarationSpecifiers &specs,
                                     const wvmcc::SourceSpan &at);
    // #336: a claimed typedef declaration declares exactly one name.
    void diagnoseClaimedTypedefList(const MemspaceAttr &claim, size_t declarators, const wvmcc::SourceSpan &at);
    // typedef-name -> the struct/union specifier it aliases (for a bare
    // `typedef struct {...} T;`). Lets `sizeof(T)` / `_Alignof(T)` resolve the
    // aggregate's layout inside a constant expression. Only consulted while
    // parsing a required constant expression (constExprDepth > 0), so the
    // general declaration path keeps the TypedefName form that codegen /
    // semantic analysis expect.
    std::unordered_map<std::string, std::shared_ptr<StructOrUnionSpecifier>> typedef_struct{};
    // Record `name` as a typedef; if its declarator is a plain identifier and
    // its specifiers name a scalar type (directly or via another simple
    // typedef), remember the underlying simple specifiers in typedef_simple;
    // if it aliases a struct/union, remember that in typedef_struct.
    void recordTypedef(const std::string &name, const DeclarationSpecifiers &specs, const DeclaratorPtr &declr);
    // Build a TypeNode for a type-name's base specifiers (Simple/struct/union/
    // enum/typedef-name) wrapped in `pointerDepth` pointer layers. Used by the
    // sizeof/_Alignof type-name forms to support abstract pointer declarators
    // (`sizeof(T *)`). Returns null if the base specifiers are empty.
    TypeNodePtr buildTypeNameNode(const DeclarationSpecifiers &specs, int pointerDepth,
                                  const std::vector<ExprPtr> &arrayDims = {});
    // #269: `base` derived by a type name's leading `*`s and its parenthesized
    // abstract declarator (`int (*)[2]` is a pointer to an array of 2 int),
    // layer by layer as a declaration's type is. Null when there is no
    // abstract declarator, when array bounds follow it, or when it has a layer
    // other than a pointer or an array (a function layer is #263's); the
    // caller then keeps the type it built before #269.
    TypeNodePtr applyAbstractDeclarator(const TypeNodePtr &base, const TypeNameDecl &tn,
                                        const std::vector<ExprPtr> &arrayDims);
    // #285: the same for a sizeof operand, where the declarator may also have
    // function layers (`int (*[2])(int)` is an array of 2 pointers to
    // function); #289: also for the type of a compound literal (the two
    // compound-literal paths). Null in the same cases as applyAbstractDeclarator, except
    // for a function layer, and when the type itself would be a function.
    TypeNodePtr sizeofAbstractDeclaratorType(const TypeNodePtr &base, const TypeNameDecl &tn,
                                             const std::vector<ExprPtr> &arrayDims);
    // Consume the pointer part of an abstract declarator (`*` `const`* …) and
    // return the pointer depth. Leaves any following tokens (e.g. `)`) in place.
    // #254: `leading`, when given, receives each `*`'s qualifiers and span.
    int parseAbstractPointerDepth(std::vector<std::pair<TypeQualifier, SourceSpan>> *leading = nullptr);
    // Consume trailing array dimensions of an abstract declarator (`[N][M]…`),
    // appending each size expression (outermost first). Leaves other tokens.
    void parseAbstractArrayDims(std::vector<ExprPtr> &dims, std::vector<SourceSpan> *stars = nullptr);
    // #173: an identifier token in an expression, folded to its value when it
    // names a visible enumeration constant (see Parser.cpp).
    ExprPtr identifierOrEnumConstant(const Token &tok);
    // #173: error if a type name's array bounds or abstract declarator make it
    // variably modified where that is not supported (docs/spec.md).
    void diagnoseVMTypeName(const std::vector<ExprPtr> &dims, const DeclaratorPtr &absDecl);
    void diagnoseBlockScopeVMTypeName(const std::vector<ExprPtr> &dims, const DeclaratorPtr &absDecl);
    bool diagnoseStarTypeName(const DeclaratorPtr &absDecl);
    // #175: error at `kw` — a `_Complex`, `_Imaginary` or `_Atomic` keyword —
    // because wvmcc supports none of those types (it defines
    // __STDC_NO_COMPLEX__ and __STDC_NO_ATOMICS__, and not
    // __STDC_IEC_559_COMPLEX__). `atomicSpecifier` tells the
    // `_Atomic ( type-name )` specifier from the qualifier (only the clause
    // cited differs). Every place that consumes one of them calls this.
    void diagnoseUnsupportedTypeKeyword(const Token &kw, bool atomicSpecifier = false);
    // #175: in a declaration whose specifiers contain no type specifier
    // (6.7.2p2), an identifier that is not a typedef-name followed by an
    // identifier or `*` was meant as a type name. `startsUnknownTypeName` is
    // the lookahead alone; `diagnoseUnknownTypeName` reports "unknown type
    // name" at the identifier, consumes it and recovers as `int`. Anything
    // else (the forms accepted today as implicit int) is left alone.
    bool startsUnknownTypeName();
    void diagnoseUnknownTypeName(DeclarationSpecifiers &specs);
    // #261: a parenthesized type name, shared by the cast path and by
    // parsePrimary's `(` (the operand of prefix ++/--). `startsParenTypeName`
    // is the check on the token after `(`; `parseParenTypeName` parses the
    // type name and its `)` (reporting `missingParen` if absent) into `out`,
    // and returns the compound literal when a `{` follows, else null.
    struct ParenTypeName {
        DeclarationSpecifiers specs;
        int pointerDepth = 0;
        std::shared_ptr<TypeNameDecl> typeName;
        DeclaratorPtr absDecl;
        std::vector<ExprPtr> arrayDims;
        // #269: the type named through the parenthesized abstract declarator
        // (applyAbstractDeclarator on the specifiers' type); null when it
        // does not apply.
        TypeNodePtr type;
    };
    bool startsParenTypeName();
    ExprPtr parseParenTypeName(const SourceSpan &lparen, const char *missingParen, ParenTypeName &out);
    // #234: the compound-literal part of parseParenTypeName, after the `)`;
    // also called by sizeof's own type-name path. Null if no `{` follows.
    ExprPtr parseCompoundLiteralAfterTypeName(const SourceSpan &lparen, const ParenTypeName &ptn);
    // Block nesting depth (0 = file scope). Enum-constant folding is limited to
    // file scope, where the name cannot be shadowed by a local variable.
    int blockDepth{0};
    // #333: memory indices claimed by wvmcc_memspace(N) definitions, for
    // TranslationUnit::memspaceClaims.
    std::vector<uint8_t> memspaceClaims_;
    // #328: a counter for StructMember::parseSeq and
    // StructOrUnionSpecifier::completedSeq (parse order).
    uint32_t parseSeq_{0};
    // Nonzero while parsing a required constant-expression (case label,
    // _Static_assert controlling expression, array bound, bit-field width).
    // In such a context an identifier naming an enumeration constant must be
    // that constant — a local variable cannot appear in a constant expression —
    // so folding it is safe even inside a function body. RAII via
    // ConstExprContext below.
    int constExprDepth{0};
    struct ConstExprContext {
        Parser &p;
        explicit ConstExprContext(Parser &parser) : p(parser) { ++p.constExprDepth; }
        ~ConstExprContext() { --p.constExprDepth; }
    };
    // labels seen in the current function (to enforce uniqueness)
    std::unordered_set<std::string> labels_in_current_function{};
    // gotos recorded in the current function (label name + span)
    std::vector<std::pair<std::string, SourceSpan>> gotos_in_current_function{};
    // current function's declaration specifiers while parsing body
    std::optional<DeclarationSpecifiers> current_function_specs{};
    // true if the current function's declarator wraps its return type in
    // one or more pointer layers (so a `void` simple specifier really means
    // `void *…` and bare `return expr;` is fine).
    bool current_function_returns_pointer{false};
    // context stack to track whether we're inside loops/switches for continue/break
    std::vector<Stmt::Kind> stmt_context_stack{};
};

} // namespace wvmcc::parser
