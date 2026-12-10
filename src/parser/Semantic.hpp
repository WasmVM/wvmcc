// Simple semantic pass for basic checks
#pragma once

#include "AST.hpp"
#include <memory>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <optional>
#include "../common.hpp"
#include "ASTVisitor.hpp"
#include "AddressTakenAnalyzer.hpp"
#include "SetjmpSites.hpp"

namespace wvmcc::parser {

class Semantic : public ASTVisitor {
public:
    explicit Semantic(const TranslationUnitPtr &tu, bool verbose = false) : verbose_(verbose), tu_(tu) {}

    // Run semantic checks and append diagnostics. Returns true if semantic
    // pass produced no error diagnostics, false otherwise.
    bool run(std::vector<wvmcc::Diagnostic> &diagnostics);

    // #255: the value of each file-scope enumeration constant as run()
    // computed it. The parser's table (Parser::getEnumConstants) has the
    // value it could compute without types, which is wrong for one whose
    // value is `sizeof expr`; code generation takes these values over it.
    const std::unordered_map<std::string, long long> &fileScopeEnumValues() const { return fileScopeEnumValues_; }

private:
    // #255: before the per-external checks, give each `sizeof expr` in a
    // file-scope array bound or enumerator value its value, in source order.
    void recordFileScopeSizeofValues();
    void recordSpecifierSizeofValues(const DeclarationSpecifiers &specs);
    std::unordered_map<std::string, long long> fileScopeEnumValues_{};
    // Enum and struct/union bodies already walked: a later reference to the
    // tag shares the body (as for memberSizesChecked_), and its values are
    // the ones at the point of definition.
    std::unordered_set<const void*> sizeofRecordedBodies_{};
    void checkExternal(const ExternalDeclPtr &e, std::vector<wvmcc::Diagnostic> &diagnostics);
    void checkDeclaration(const DeclarationPtr &d, std::vector<wvmcc::Diagnostic> &diagnostics);
    void checkFunction(const FunctionDefPtr &f, std::vector<wvmcc::Diagnostic> &diagnostics);
    // #321: the declaration constraints checked alike at file scope
    // (checkDeclaration) and at block scope (onDeclaration).
    void checkDeclarationConstraints(const DeclarationPtr &d, std::vector<wvmcc::Diagnostic> &diagnostics);
    // #321: 6.7.6.3p2/p3/p10 on every function declarator in `decl` (and, in
    // turn, in its parameters' declarators). `definition` skips the identifier
    // list of the declarator a function definition defines.
    void checkFunctionDeclarators(const DeclaratorPtr &decl, bool definition,
                                  std::vector<wvmcc::Diagnostic> &diagnostics);
    // #321: 6.7.2.1p3 and 6.7.5p4 on the members of each struct/union body in `specs`.
    void checkStructMembers(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics);
    // #321: the natural alignment of a type, or 0 when it cannot be computed.
    long long naturalAlignment(const TypeNodePtr &t) const;
    // #321: 6.7.5p4 for one declaration's `_Alignas` set against its type.
    void diagnoseWeakAlignment(const DeclarationSpecifiers &specs, const TypeNodePtr &t,
                               const wvmcc::SourceSpan &span, std::vector<wvmcc::Diagnostic> &diagnostics) const;
    // #321: 6.7.2.2p2, an enumerator value of unsigned type whose value read
    // as long long is negative exceeds every int.
    void diagnoseUnsignedEnumerator(const ExprPtr &value, long long v,
                                    std::vector<wvmcc::Diagnostic> &diagnostics);
    void diagnoseUnsignedEnumerators(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics);
    std::unordered_set<const void*> enumRangeChecked_{};
    std::unordered_set<const void*> structMembersChecked_{};
public:
    // #321: 6.7.9p2/p14/p15, an array initialized by a string literal.
    // #331: public for the brace-list walk (validateInitializerAgainstType).
    void diagnoseStringArrayInit(const TypeNodePtr &t, const InitializerPtr &init,
                                 std::vector<wvmcc::Diagnostic> &diagnostics) const;
private:
    // #321 (A40): tags defined in each open block scope, and (A28) the names
    // with linkage declared in it; pushed/popped with localScopes.
    std::vector<std::unordered_set<std::string>> blockTagDefs_{};
    std::vector<std::unordered_set<std::string>> blockLinkageScope_{};
    std::unordered_set<const void*> blockSeenTagBodies_{};
    // #321 (A46): file-scope `static` arrays of unknown size with no initializer.
    struct PendingStaticArray { std::string name; wvmcc::SourceSpan span{}; };
    std::vector<PendingStaticArray> pendingStaticArrays_{};
    void recordDef(const std::string &name, const wvmcc::SourceSpan &span);
    // Whether the declaration-specifiers name a function type, i.e. whether a
    // qualifier on them qualifies a function type (C 6.7.3p10, undefined).
    // Independent of the declarator: derivations apply *after* the qualifier.
    bool specifiersNameFunctionType(const DeclarationSpecifiers &specs) const;
    // #254: 6.7.3p2, a pointer to a function type shall not be
    // restrict-qualified. Reports each such pointer of a declaration (its
    // declarator's `* restrict` layers, its parameters', and a `restrict` in
    // the specifiers that qualifies a pointer-to-function typedef) at the `*`,
    // or at the `restrict` keyword for the specifier form.
    void diagnoseRestrictFunctionPointer(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl,
                                         std::vector<wvmcc::Diagnostic> &diagnostics) const;
    // The declarator walk of the above; `baseIsFunction` is whether the type
    // the declarator derives from is a function type.
    void diagnoseRestrictFunctionPointerLayers(const DeclaratorPtr &decl, bool baseIsFunction,
                                               std::vector<wvmcc::Diagnostic> &diagnostics) const;
    // #260/#266: 6.7.3p2, the other half. A `restrict` in the specifiers
    // qualifies the type the specifiers themselves name; when that type is not
    // a pointer, reports "restrict requires a pointer type" at the keyword.
    void diagnoseRestrictNonPointer(const DeclarationSpecifiers &specs,
                                    std::vector<wvmcc::Diagnostic> &diagnostics) const;

    bool verbose_ = false;
    TranslationUnitPtr tu_{};
    std::unordered_map<std::string, int> defCount{};
    std::unordered_map<std::string, wvmcc::SourceSpan> firstDefSpan{};
    // File-scope object names with at least one tentative definition (6.9.2):
    // an uninitialized, non-extern declaration. Tentative definitions collapse,
    // so they do not count toward the multiple-definitions check, but they DO
    // provide an external definition (so no "used but undefined" warning).
    std::unordered_set<std::string> tentativeDefs{};
    // File-scope names that decay to an address constant (arrays and functions),
    // collected up front so the static-initializer-constant check (which runs
    // before per-expression types are computed) can accept `static int *p = arr;`
    // and `static fn_t f = func;`.
    std::unordered_set<std::string> addressConstantNames_{};
    // Identifier uses that may need an external definition, keyed by name with
    // the span of the first use (#27: gives the end-of-TU warning a location).
    std::unordered_map<std::string, wvmcc::SourceSpan> usedNames{};
    // Uses in an *evaluated* context only: usedNames also collects identifiers
    // appearing inside a `sizeof` operand, which 6.9p3 explicitly does not
    // count as a use. Kept separate so the long-standing "no external
    // definition" warning above keeps its existing (broader) trigger.
    std::unordered_map<std::string, wvmcc::SourceSpan> evaluatedUses{};
    // recorded declaration signatures for compatibility checks
    std::unordered_map<std::string, std::string> declaredSignatures{};
    // recorded canonical type representations for compatibility checks (structural)
    std::unordered_map<std::string, std::shared_ptr<TypeNode>> declaredTypeRepr{};
    // record the span of the first-seen declaration for better diagnostics
    std::unordered_map<std::string, wvmcc::SourceSpan> declaredSignatureSpan{};
    // ASTVisitor hooks
    void onIdent(const ASTVisitor::IdentifierExprPtr &id) override;
    void onFunctionDef(const FunctionDefPtr &f) override;
    void onStaticAssert(const ExternalDecl::StaticAssertPtr &sa) override;
    void onDeclaration(const DeclarationPtr &d) override;
    // function enter/exit hooks for block-scope checks
    void onEnterFunction(const FunctionDefPtr &f) override;
    void onExitFunction(const FunctionDefPtr &f) override;
    // full-expression and block-scope hooks (constraint diagnostics)
    void onExpr(const ExprPtr &e) override;
    // #226: the designator checks of a declaration's initializer, for a
    // compound literal's.
    void onCompoundLiteral(const std::shared_ptr<CompoundLiteral> &cl) override;
    // #254: the restrict check of a cast's, sizeof's or compound literal's
    // type-name.
    void onTypeName(const std::shared_ptr<TypeNameDecl> &tn) override;
    void onStmt(const StmtPtr &s) override;
    void onEnterBlock() override;
    void onExitBlock() override;

    // Local (block-scope) symbol information used by typeOfExpr / constraint
    // checks. File-scope objects use declaredTypeRepr; block-scope objects are
    // not recorded there, so they are tracked here in a scope stack.
    struct LocalSym {
        std::shared_ptr<TypeNode> type; // canonical type of the object
        bool isConst{false};            // top-level const-qualified object
        bool isRegister{false};         // declared with `register` (6.7.1p6)
        bool staticStorage{false};      // #259: static storage duration (`static`, not `_Thread_local`)
        bool threadLocal{false};        // #317: `_Thread_local` (not an automatic object)
        const Declaration *decl{nullptr}; // #317: the declaring node of a block-scope object
        int paramIndex{-1};             // #317: index into FunctionDef::params, for a parameter
        wvmcc::SourceSpan span{};       // declaration span (for redefinition diag)
    };
    // Stack of block scopes (innermost last). Each maps name -> LocalSym.
    std::vector<std::unordered_map<std::string, LocalSym>> localScopes{};
    // Block-scope typedef-names, pushed/popped in lockstep with localScopes.
    // Kept separate from LocalSym rather than folded into it: localScopes feeds
    // onIdent() and typeOfExpr(), which treat every entry as an object, so a
    // typedef-name recorded there would leak into unrelated diagnostics. Only
    // canonicalTypeRepr()'s typedef resolution reads this.
    std::vector<std::unordered_map<std::string, DeclarationPtr>> localTypedefs{};
    // Innermost-first lookup of a block-scope typedef-name; null if not found.
    DeclarationPtr lookupLocalTypedef(const std::string &name) const;
    // #302: file-scope typedef-names declared so far, in source order (the
    // first declaration of a name wins), filled by onDeclaration.
    std::unordered_map<std::string, DeclarationPtr> fileTypedefs_{};
    DeclarationPtr lookupFileTypedef(const std::string &name) const;
    // #295, #302: record, on each typedef-name in `specs` (and in the member
    // specifiers of a struct or union defined there), the typedef it denotes
    // here (TypeSpecifier::typedefDecl): the innermost block-scope one, else
    // the file-scope one declared so far. A struct or union body is visited
    // once, where it is first seen: that is its definition, and a later
    // reference shares the same specifier.
    void bindTypedefNames(DeclarationSpecifiers &specs) const;
    mutable std::unordered_set<const StructOrUnionSpecifier *> seenStructBodies_{};
    // Look up a name in the local scope stack (innermost first). Returns
    // nullptr if not found.
    const LocalSym *lookupLocal(const std::string &name) const;
    // Record a block-scope object in the current scope; returns false (and does
    // not overwrite) if the name already exists in the *current* scope.
    bool declareLocal(const std::string &name, const LocalSym &sym);
    // internal (static) definitions tracking: name -> (span, definitive)
    std::unordered_map<std::string, std::pair<wvmcc::SourceSpan, bool>> internalDefs{};
    // pointers to StructOrUnionSpecifier objects already recorded as definitions
    // (prevents forward references via shared pointers from being flagged as duplicates)
    std::unordered_set<const void*> seenSuDefs_{};
    // pointers to EnumSpecifier objects already recorded as definitions
    // (same dedup purpose for enums — parser reuses the registered pointer)
    std::unordered_set<const void*> seenEnumDefs_{};
    // recorded tag definitions: tag name -> span (for struct/union and enum definitions)
    std::unordered_map<std::string, wvmcc::SourceSpan> structUnionTagDefs{};
    // File-scope internal-linkage (static) tentative definitions naming a
    // struct/union tag (C 6.9.2p3). The tag may be completed later in the TU, so
    // completeness is checked at end of translation unit (Semantic::run).
    struct PendingTentativeType {
        std::string tag;            // struct/union tag name
        bool isUnion{false};
        wvmcc::SourceSpan span{};
    };
    std::vector<PendingTentativeType> pendingStaticTentativeTypes_{};
    // True while traversing the body of an inline definition with external
    // linkage (declared `inline`, neither `static` nor `extern`). Such a
    // definition shall not define a modifiable static-duration object
    // (C 6.7.4p3).
    bool inInlineExternalDef_{false};
    std::unordered_map<std::string, wvmcc::SourceSpan> enumTagDefs{};
    // Every enumerator name seen in the TU. An enumeration constant is not an
    // object and needs no external definition (#27: filters the end-of-TU
    // "no external definition" warning).
    std::unordered_set<std::string> enumeratorNames_{};
    // #215: names declared at block scope with linkage (`extern` objects and
    // function declarations). The end-of-TU check keeps its warning for them
    // and reports any other undeclared name as an error.
    std::unordered_set<std::string> blockLinkageNames_{};
    // #259: those of them that decay to an address constant (arrays and
    // functions), for a block-scope static initializer.
    std::unordered_set<std::string> blockExternAddressNames_{};
    // #274: the type a block-scope extern object declaration gives its name.
    // typeOfExpr uses it only when the name is neither a local nor recorded at
    // file scope yet (its definition may come later in the TU or be in
    // another TU), so `ea` in `*(ea + 1)` has the type `extern int ea[3];`
    // gives it. One map per block scope, pushed and popped in lockstep with
    // localScopes, so the type is not visible after the declaring block ends
    // (6.2.1p4).
    std::vector<std::unordered_map<std::string, std::shared_ptr<TypeNode>>> blockExternTypes_{};
    // #259: file-scope _Thread_local objects, and those a block-scope
    // `extern _Thread_local` declaration names. Their storage duration is
    // thread, not static, so their address is not an address constant
    // (6.6p9) in a block-scope static initializer.
    std::unordered_set<std::string> fileScopeThreadLocalNames_{};
    // recorded tag *kind* per tag name for tag-kind-mismatch detection
    // (C 6.7.2.3p2): a tag may only be re-used with the same kind. Value is one
    // of 's' (struct), 'u' (union), 'e' (enum).
    std::unordered_map<std::string, char> tagKinds_{};
    // Scan declaration/function specifiers for struct/union/enum tag references
    // and emit a diagnostic when a tag is used with a different kind than it was
    // first introduced with.
    void checkTagKinds(const DeclarationSpecifiers &specs, const wvmcc::SourceSpan &span, std::vector<wvmcc::Diagnostic> &diagnostics);
    // Validate bit-field widths (C 6.7.2.1p4) in any struct/union specifier with
    // a body appearing in `specs` (recurses into nested aggregates and _Atomic).
    // #252: each body is checked once (bitfieldsChecked_), however many
    // declarations name it.
    void checkBitfields(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics);
    std::unordered_set<const void*> bitfieldsChecked_{};
    // #218: a struct/union member's constant array size shall be greater than
    // zero (6.7.6.2p1), as for an object. Each struct/union body is checked
    // once (memberSizesChecked_), however many declarations name it.
    void checkMemberArraySizes(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics);
    std::unordered_set<const void*> memberSizesChecked_{};
    // #254: diagnoseRestrictFunctionPointer for every member of each
    // struct/union body, once per body (memberRestrictChecked_).
    void checkMemberRestrictPointers(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics);
    std::unordered_set<const void*> memberRestrictChecked_{};
    // #281: a struct/union member shall not have a variably modified type
    // (6.7.2.1p9, 6.7.6.2p2): one error per such member declarator, at its
    // name, once per body (memberVMChecked_). The caller installs the type
    // resolver a block-scope bound needs.
    void checkMemberVariablyModified(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics);
    std::unordered_set<const void*> memberVMChecked_{};
    // restrict associations: object name -> (restrict pointer name, span)
    std::unordered_map<std::string, std::pair<std::string, wvmcc::SourceSpan>> restrictAssoc{};
    // Function declaration summary per TU for inline rules
    struct FuncDeclInfo {
        int totalDecls = 0;
        int inlineDecls = 0;
        int externDecls = 0;
        int staticDecls = 0;
        bool hasDef = false;
        bool defIsInline = false;
        // True only when the declarator really declares a *function*.
        // isFunctionDeclarator() below answers "does the chain contain a
        // function layer", which is also true of `void (*fp)(void)` and
        // `void (*tbl[4])(void)` — objects, not functions. The 6.9p3 check
        // must not fire on those, so it consults the canonical type instead.
        bool declaresFunctionType = false;
    };
    std::unordered_map<std::string, FuncDeclInfo> functionDecls{};
    // names for which all file-scope declarations include inline (without extern)
    std::unordered_set<std::string> inlineOnlyNames{};
    // Alignment information: canonical text and optional parsed numeric value
    struct AlignInfo {
        std::string canon;
        std::optional<long long> value;
    };
    // alignment specifiers seen for declarations (name -> AlignInfo)
    std::unordered_map<std::string, AlignInfo> seenAlign{};
    // span where an alignment spec was first seen for a name
    std::unordered_map<std::string, wvmcc::SourceSpan> seenAlignSpan{};
    // alignment specifiers recorded for definitions (name -> AlignInfo; empty.canon means no align)
    std::unordered_map<std::string, AlignInfo> defAlign{};
    // span where a definition's alignment was recorded
    std::unordered_map<std::string, wvmcc::SourceSpan> defAlignSpan{};
    // current function nesting depth
    int functionDepth{0};
    // #221: names declared at file scope so far in traversal order (objects,
    // functions, typedef-names, enumeration constants), the enumeration
    // constants declared at block scope so far, and the uses of a file-scope
    // name met before its declaration (6.2.1p7, 6.5.1p2).
    std::unordered_set<std::string> fileScopeDeclaredSoFar_{};
    std::unordered_set<std::string> blockEnumeratorsSoFar_{};
    struct UseBeforeDeclaration { std::string name; wvmcc::SourceSpan span; };
    std::vector<UseBeforeDeclaration> usesBeforeDeclaration_{};
    void recordEnumerators(const DeclarationSpecifiers &specs, std::unordered_set<std::string> &into);
    // Compute alignment information from DeclarationSpecifiers (exprs and strings) with access to TU
    std::pair<std::optional<long long>, std::string> computeAlignFromSpecsTU(const DeclarationSpecifiers &specs) const;
    // Result of expression type analysis
    struct ExprTypeResult {
        std::shared_ptr<TypeNode> type;
        bool isLvalue{false};
        bool isFunctionDesignator{false};
        bool isVoid{false};
        bool isConst{false};     // lvalue designates a const-qualified object
        bool isBitfield{false};  // lvalue designates a bit-field member (6.5.3.2p1)
        bool isRegister{false};  // lvalue designates a register-declared object
    };
public:
    // structural comparison of TypeNode
    static bool typeNodesEqual(const std::shared_ptr<TypeNode> &a, const std::shared_ptr<TypeNode> &b);
    // #320: whether a _Generic association of type `assoc` is selected by a
    // controlling expression of type `ctrl` (6.5.1.1p3): the controlling type
    // loses its top-level qualifiers (lvalue conversion, 6.3.2.1p2), the
    // association keeps all of its own, and they must agree at every level.
    static bool genericAssocMatches(const std::shared_ptr<TypeNode> &assoc, const std::shared_ptr<TypeNode> &ctrl);
    // Compute the type and value category of an expression for semantic checks.
    ExprTypeResult typeOfExpr(const ExprPtr &e) const;
    // #239: whether `e` is an rvalue by its kind alone (it cannot designate an
    // object), so ++/-- on it is a constraint violation (6.5.2.4p1, 6.5.3.1p1).
    bool isDefinitelyRvalue(const ExprPtr &e) const;
    // #320: whether evaluating `e` reads an object or has a side effect, which
    // no constant expression does (6.6p3, p6), so `e` is no null pointer
    // constant. Operands of sizeof/_Alignof and _Generic are not looked into.
    bool readsObjectValue(const ExprPtr &e) const;
    // #322/#320: the value of an integer constant expression, with an
    // enumeration constant the parser left as a name (a file-scope one not
    // hidden by a local declaration) given its value; nullopt otherwise.
    std::optional<long long> evalIceInScope(const ExprPtr &e) const;
    // #320: 6.7.9p11 for an object with static storage duration, whose scalar
    // initializer expression is checked as in 6.5.16.1p1; reported at the
    // declared identifier. A struct/union or void initializer is left to the
    // constant-initializer check.
    void diagnoseStaticScalarInit(const DeclarationPtr &d, const std::shared_ptr<TypeNode> &t);
    // #320: what makes `r` (the expression `rexpr`) unassignable to an object
    // of type `left` under 6.5.16.1p1 — a phrase to follow "assignment",
    // "initialization", "passing argument N of 'f'" or "return" — or empty
    // when the types are not known well enough to tell.
    std::string assignMismatch(const std::shared_ptr<TypeNode> &left, const ExprTypeResult &r,
                               const ExprPtr &rexpr) const;
    // Whether an expression / initializer is a valid constant for an object with
    // static storage duration (6.6p7-9). Members (not free functions) so the
    // identifier case can consult typeOfExpr: a bare identifier naming an array
    // or function decays to an address constant, while a scalar object's value
    // is not constant.
    bool exprIsStaticInitConstant(const ExprPtr &e) const;
    // #259: the same for a block-scope static or _Thread_local scalar's
    // initializer, where names may denote automatic objects. On false,
    // `culprit` is the subexpression host cc reports (see blockInitCulpritSpan).
    bool exprIsBlockStaticInitConstant(const ExprPtr &e, ExprPtr &culprit) const;
    // #259: whether `&lv` is an address constant at block scope: lv designates
    // an object of static storage duration, or a string literal.
    bool blockAddressConstantOperand(const ExprPtr &lv) const;
    // #280: whether `e` is an arithmetic constant expression (6.6p8): its
    // operands are arithmetic constants and its casts convert arithmetic types
    // to arithmetic types, so `(long)&obj` is not one. The operand of a cast to
    // a non-pointer type in a static initializer must be one.
    bool exprIsArithmeticConstant(const ExprPtr &e) const;
    // #280: whether the cast's type is a pointer type (typedefs resolved).
    bool castIsToPointer(const ExprPtr &castExpr) const;
    bool initializerIsConstant(const InitializerPtr &init, std::vector<wvmcc::Diagnostic> &diagnostics) const;
    // #265: whether `&lv` takes the address of a file-scope _Thread_local
    // object, directly or through `.` and `[ ]` (6.6p9, 6.2.4p4).
    bool addressOperandIsThreadLocal(const ExprPtr &lv) const;
    // #270: for an expression exprIsStaticInitConstant rejects, the
    // subexpression host cc reports (see fileInitCulpritSpan).
    ExprPtr staticInitCulprit(const ExprPtr &e) const;
    // #270: initializerIsConstant's walk, in the same order; on false,
    // `culprit` is the first non-constant element's culprit, or stays null
    // when what failed is not an element (a designator index, an empty clause).
    bool initializerCulprit(const InitializerPtr &init, ExprPtr &culprit) const;
    // #270: where host cc reports a file-scope culprit.
    wvmcc::SourceSpan fileInitCulpritSpan(const ExprPtr &c) const;
    // Build a TypeNode from a declaration-specifiers + declarator.
    // `inParamPrototype` indicates parameter prototype scope (affects VLA handling).
    // Public so static helper functions in Semantic.cpp can call it.
    // #173: error for a variably modified layer in `decl` (see Semantic.cpp).
    void diagnoseVMDeclarator(const DeclaratorPtr &decl, bool allowObjectLayers);
    // #296 (D7): error for a `[*]` layer of `decl`'s own chain, at the `*`.
    // Returns whether one was reported.
    bool diagnoseStarLayer(const DeclaratorPtr &decl);
    // #296 (D6): checks the bounds of parameters that #296 accepts or
    // evaluates: every parameter list reached through `decl` is a prototype.
    void checkDeclaratorParamBounds(const DeclaratorPtr &decl);
    // #324: visits the array bounds of `decl`'s own chain (not its
    // parameters'), so their identifiers are checked as any use is.
    void visitOwnArrayBounds(const DeclaratorPtr &decl);
    // #323: __attribute__((wvmcc_memidx(N))) on an object declaration: N
    // must be 2..14, and only a file-scope declaration may carry it.
    // #333: the memory a wvmcc_memspace(N) claim puts every object of `t` in.
    // A claimed struct or union is its own claim; an unclaimed one takes the
    // claim of the members it embeds (an array takes its element's). nullopt =
    // no claim (#337: 0 is a claim for mem[0]), -1 = members claimed for
    // different memories.
    std::optional<int> memspaceOfType(const std::shared_ptr<TypeNode> &t, int depth = 0) const;
    // #333: a struct or union defined in `specs` (at any nesting) that embeds a
    // member claimed for another memory than its own.
    void checkMemspaceMembers(const DeclarationSpecifiers &specs, std::vector<wvmcc::Diagnostic> &diagnostics) const;
    // #333: an object of a claimed type defined where it would not live in the
    // claimed memory, or a claimed type passed or returned by value.
    void checkMemspaceDeclaration(const DeclarationPtr &d, bool fileScope,
                                  std::vector<wvmcc::Diagnostic> &diagnostics) const;
    void checkMemspaceSignature(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl,
                                const wvmcc::SourceSpan &span, std::vector<wvmcc::Diagnostic> &diagnostics) const;
    void checkMemidxAttribute(const DeclarationPtr &d, bool fileScope,
                              std::vector<wvmcc::Diagnostic> &diagnostics) const;
    void checkParamBounds(const std::vector<Parameter> &params, bool isDefinition);
    void checkParamBound(const ExprPtr &bound, bool evaluated);
    // #293: the constraints on a block-scope VLA declaration (see Semantic.cpp).
    void diagnoseBlockScopeVLA(const DeclarationPtr &d);
    bool isBlockScopeVMObject(const DeclaratorPtr &decl) const;
    void diagnoseBlockScopeVM(const DeclarationPtr &d);
    void resolveCompoundLiteralType(const std::shared_ptr<CompoundLiteral> &cl) const;
    std::shared_ptr<TypeNode> buildTypeFromDeclaration(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl, bool inParamPrototype = false, bool *outVariablyModified = nullptr) const;
    // Produce a canonical type representation by resolving typedef-names via
    // the translation unit and expanding underlying type representations.
    // Public so codegen can resolve typedef-named parameter/local types to
    // their underlying struct/union (needed for member access).
    std::shared_ptr<TypeNode> canonicalTypeRepr(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl) const;
    // #236: a type name's TypeNode with each typedef-name the parser kept as a
    // spelling (a Builtin with only `text`) replaced by the typedef's type, as
    // canonicalTypeRepr resolves it for a declaration. The nodes it returns are
    // new, so completing an array's size on them leaves the typedef alone.
    std::shared_ptr<TypeNode> resolveTypeNameTypedefs(const std::shared_ptr<TypeNode> &t) const;
    // The return type of the function a declaration names: the full declarator
    // is built, so every derivation layer around the identifier is kept, and
    // the Function layer's element is the return type. `int (*g(void))[3]`
    // returns a pointer to an array, not a pointer to int. Null when the
    // declaration does not name a function.
    std::shared_ptr<TypeNode> functionReturnType(const DeclarationSpecifiers &specs, const DeclaratorPtr &decl) const;

private:
    // pointer to diagnostics vector during a run so hooks can append
    std::vector<wvmcc::Diagnostic> *curDiagnostics{nullptr};
    // #317: constraints codegen used to diagnose, checked here so that they run
    // before the AST passes. A goto or a switch's case/default label entering
    // the scope of an identifier of variably modified type (6.8.6.1p1,
    // 6.8.4.2p2), checked once the whole body is known.
    void checkJumpsIntoVmScope(const FunctionDefPtr &f);
    // 6.8.4.2p3: the case and default labels of one switch statement.
    // #322: how a case value converts is found when the switch is reached
    // (the controlling expression's names are in scope then); the labels are
    // checked when the function ends, after onStmt has given each `sizeof
    // expr` in a label its value with the scope of that label.
    enum class SwitchConv { Unknown, Wide, U32, I32 };
    SwitchConv switchConversion(const SwitchStmt &s) const;
    void checkSwitchLabels(const SwitchStmt &s, SwitchConv conv);
    std::vector<std::pair<std::shared_ptr<const SwitchStmt>, SwitchConv>> pendingSwitches_{};
    // typeOfExpr may run more than once on an expression; a diagnostic it
    // issues for #317 is reported for the first run only.
    mutable std::unordered_set<const Expr *> reportedOnce_{};
    // #323: whether this TU calls setjmp, and where it calls
    // __builtin_wvmcc_longjmp — a TU that does both is rejected, in any order.
    mutable bool tuCallsSetjmp_{false};
    mutable std::vector<ExprPtr> longjmpCalls_{};
    void checkLongjmpTagOwner(std::vector<wvmcc::Diagnostic> &diagnostics) const;
    // #317 group B: wvmcc builtins and limits codegen used to reject.
    // Facts about the function being analyzed, from onEnterFunction: whether
    // it is variadic, which objects have their address taken (what codegen
    // keeps out of Wasm locals), and which setjmp calls are 7.13.1.1p4 sites.
    bool curFnVariadic_{false};
    std::shared_ptr<TypeNode> curFnReturnType_{};   // #320: for 6.8.6.4p3
    const Expr *pendingReturnValue_{nullptr};        // #320: checked by onExpr
    AddressTakenResult curAddressTaken_{};
    setjmpsites::Sites curSetjmpSites_{};
    bool freestanding_{false};
    // The checks of a call to a wvmcc builtin, and of the variadic arguments of
    // any call; from typeOfExpr's Call case.
    void checkCall(const std::shared_ptr<CallExpr> &c, const std::shared_ptr<TypeNode> &fnType,
                   const std::vector<ExprTypeResult> &argTypes) const;
    // A va_list argument of va_start/va_copy, which wvmcc keeps in a Wasm local.
    void checkVaListLocal(const ExprPtr &ap) const;
    // 6.7.9p17 brace elision onto a member or element with no scalar member;
    // for an object initialized by code (block-scope automatic, or a compound
    // literal in a function body).
    void checkEmptyAggregateInit(const std::shared_ptr<TypeNode> &type, const InitializerPtr &init) const;
public:
    // #317: -ffreestanding (setjmp needs the hosted runtime).
    void setFreestanding(bool freestanding) { freestanding_ = freestanding; }
private:
};

} // namespace wvmcc::parser
