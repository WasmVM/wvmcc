#include <cstdint>
#include "Parser.hpp"
#include <cassert>
#include <algorithm>
#include <iostream>
#include "ConstExprEval.hpp"

namespace wvmcc::parser {

Parser::Parser(Lexer &lexer) : lex(lexer) {
    // Predefined builtin typedef-names. __builtin_va_list is the variadic
    // arg-list cookie; we represent it as a Wasm i64 (a pointer to the
    // current variadic-arg slot on the shadow stack).
    typedef_names.insert("__builtin_va_list");
}

static bool declaratorContainsPointer(const DeclaratorPtr &d);

// Evaluate an integer constant expression (very small evaluator).
// Returns std::nullopt if not a constant integer.
// integer constant evaluation is provided by ConstExprEvaluator

std::vector<GnuAttribute> Parser::parseGnuAttributeSpecifierList() {
    std::vector<GnuAttribute> result;
    while (auto p = lex.peek()) {
        if (p->kind() != TokenKind::Identifier || p->lexeme() != "__attribute__") break;
        lex.next(); // consume __attribute__
        if (!acceptPunct("(") || !acceptPunct("(")) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "expected '((' after __attribute__";
            if (lex.peek()) d.span = lex.peek()->span;
            diagnostics.push_back(std::move(d));
            return result;
        }
        // attribute-list: zero or more attributes separated by ','
        while (auto q = lex.peek()) {
            if (q->kind() == TokenKind::Punctuator && q->lexeme() == ")") break;
            // attribute name: identifier or keyword (GCC permits keywords like 'const')
            if (q->kind() != TokenKind::Identifier && q->kind() != TokenKind::Keyword) {
                // unrecognized token in attribute list; skip to recover
                lex.next();
                continue;
            }
            GnuAttribute attr;
            attr.name = q->lexeme();
            lex.next();
            if (acceptPunct("(")) {
                while (auto r = lex.peek()) {
                    if (r->kind() == TokenKind::Punctuator && r->lexeme() == ")") break;
                    if (r->kind() == TokenKind::StringLiteral) {
                        attr.stringArgs.push_back(r->lexeme());
                    } else if (auto* it = std::get_if<IntegerToken>(&r->v)) {
                        attr.intArgs.push_back((long long)it->info.value);
                    }
                    // string literals, identifiers, integers: consume; commas separate them
                    lex.next();
                    if (auto sep = lex.peek(); sep && sep->kind() == TokenKind::Punctuator && sep->lexeme() == ",") {
                        lex.next();
                    }
                }
                expectClose(")");   // #217
            }
            result.push_back(std::move(attr));
            // optional comma between attributes
            if (auto sep = lex.peek(); sep && sep->kind() == TokenKind::Punctuator && sep->lexeme() == ",") {
                lex.next();
            }
        }
        // expect '))'
        expectClose(")");   // #217
        expectClose(")");   // #217
    }
    return result;
}

int Parser::parseAbstractPointerDepth(std::vector<std::pair<TypeQualifier, SourceSpan>> *leading) {
    int depth = 0;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "*") {
        const SourceSpan star = lex.next()->span;
        depth++;
        TypeQualifier q = TypeQualifier::None;
        // Skip type-qualifiers after `*` (`const`/`volatile`/`restrict`/`_Atomic`).
        while (lex.peek() && lex.peek()->kind() == TokenKind::Keyword) {
            const auto &kw = lex.peek()->lexeme();
            if (kw == "const") q |= TypeQualifier::Const;
            else if (kw == "volatile") q |= TypeQualifier::Volatile;
            else if (kw == "restrict") q |= TypeQualifier::Restrict;
            else if (kw == "_Atomic") { q |= TypeQualifier::Atomic; diagnoseUnsupportedTypeKeyword(*lex.peek()); }   // #175
            else break;
            lex.next();
        }
        if (leading) leading->emplace_back(q, star);
    }
    return depth;
}

void Parser::parseAbstractArrayDims(std::vector<ExprPtr> &dims, std::vector<SourceSpan> *stars) {
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "[") {
        lex.next();
        // #296 (D7): `[*]`. These bounds belong to a type name of an
        // expression, never to a prototype's parameter, so `[*]` is not
        // allowed here. A caller that reports it itself passes `stars`.
        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "*") {
            auto star = *lex.next();
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "]") {
                lex.next();
                if (stars) stars->push_back(star.span);
                else {
                    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
                    d.message = ConstExprEvaluator::kStarOutsidePrototype;
                    d.span = star.span;
                    diagnostics.push_back(std::move(d));
                }
                dims.push_back(nullptr);
                continue;
            }
            lex.pushBack(star);
        }
        ExprPtr sz = nullptr;
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "]")) {
            ScopedFoldContext _sfc(*this);
            sz = parseAssignmentExpression();
        }
        expectClose("]");   // #217
        dims.push_back(sz);
    }
}

TypeNodePtr Parser::buildTypeNameNode(const DeclarationSpecifiers &specs, int pointerDepth,
                                      const std::vector<ExprPtr> &arrayDims) {
    if (specs.typeSpecifiers.empty()) return nullptr;
    const auto &ts = specs.typeSpecifiers.front();
    using K = DeclarationSpecifiers::TypeSpecifier::Kind;
    auto tn = make_ast<TypeNode>();
    if (ts.kind == K::Simple) {
        tn->kind = TypeNode::Kind::Builtin;
        tn->simple = ts.simple;
    } else if (ts.kind == K::StructOrUnion && ts.su) {
        tn->kind = (ts.su->kind == StructOrUnionSpecifier::Kind::Struct)
                       ? TypeNode::Kind::Struct : TypeNode::Kind::Union;
        tn->su = ts.su;
    } else if (ts.kind == K::Enum) {
        tn->kind = TypeNode::Kind::Enum;
    } else {
        // typedef-name / other: keep the spelling so codegen can resolve it.
        tn->kind = TypeNode::Kind::Builtin;
        tn->text = ts.text;
    }
    tn->qual = specs.typeQualFlags | ts.typedefQual;   // #320
    if (ts.kind == K::Simple) tn->memspace = ts.typedefMemspace;   // #336
    // Pointers bind innermost (`int *[10]` is array-of-pointer), so apply the
    // pointer layers before the array dimensions.
    for (int i = 0; i < pointerDepth; ++i) {
        auto p = make_ast<TypeNode>();
        p->kind = TypeNode::Kind::Pointer;
        p->pointee = tn;
        tn = p;
    }
    // Array dimensions: the outermost dimension is listed first, so wrap from
    // the innermost (last) dimension outward.
    for (auto it = arrayDims.rbegin(); it != arrayDims.rend(); ++it) {
        auto a = make_ast<TypeNode>();
        a->kind = TypeNode::Kind::Array;
        a->element = tn;
        if (*it) a->sizeExpr = *it;
        tn = a;
    }
    return tn;
}

// #269: the type of a type name with a parenthesized abstract declarator,
// `int (*)[2]` or `int *(*)[2]`. parseDeclarator has read the declarator and
// the suffixes after its `)` (attachDeclaratorHole puts the `[2]` beneath the
// `*`), so the layers are applied as Semantic's applyDeclaratorLayers applies
// a declaration's (6.7.6): the leading `*`s first, which bind innermost, then
// the declarator from its deepest layer out. A pointer layer keeps its
// qualifiers, as a declaration's does; the leading `*`s get none, as before.
TypeNodePtr Parser::applyAbstractDeclarator(const TypeNodePtr &base, const TypeNameDecl &tn,
                                            const std::vector<ExprPtr> &arrayDims) {
    if (!base || !tn.absDecl || !arrayDims.empty()) return nullptr;
    std::vector<DeclaratorPtr> layers;
    for (auto cur = tn.absDecl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind != Declarator::Kind::Pointer && cur->kind != Declarator::Kind::Array)
            return nullptr;
        layers.push_back(cur);
    }
    // A run of array suffixes at the top of the chain is stacked outermost
    // first (see reverseTopArrayRun in Semantic.cpp); put it in derivation order.
    size_t topArrays = 0;
    while (topArrays < layers.size() && layers[topArrays]->kind == Declarator::Kind::Array) ++topArrays;
    std::reverse(layers.begin(), layers.begin() + topArrays);
    TypeNodePtr cur = base;
    for (size_t i = 0; i < tn.leadingPointers.size(); ++i) {
        auto p = make_ast<TypeNode>();
        p->kind = TypeNode::Kind::Pointer;
        p->pointee = cur;
        cur = p;
    }
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
        const auto &layer = *it;
        if (layer->kind == Declarator::Kind::Pointer) {
            auto p = make_ast<TypeNode>();
            p->kind = TypeNode::Kind::Pointer;
            p->pointee = cur;
            p->ptrQual = layer->ptrQual;
            cur = p;
        } else {
            auto a = make_ast<TypeNode>();
            a->kind = TypeNode::Kind::Array;
            a->element = cur;
            a->arrayIsStar = layer->array.isStar;
            a->arrayIsStatic = layer->array.isStatic;
            a->arrayQual = layer->array.qual;
            if (layer->array.size.has_value()) a->sizeExpr = layer->array.size.value();
            cur = a;
        }
    }
    return cur;
}

// #285: applyAbstractDeclarator's layer walk with function layers as well,
// for the sizeof(type-name) path and (#289) the type of a compound literal,
// in parseParenTypeName and in sizeof's own compound-literal branch (cast and
// _Alignof keep applyAbstractDeclarator). A function layer is a function
// returning the type built so far (6.7.6.3); its parameters are not built:
// a pointer's size does not depend on what it points to, and for a compound
// literal Semantic adds them (fillCompoundLiteralFunctionParams). A
// type that is a function itself (sizeof of a function type, 6.5.3.4p1) gives
// null, so the caller keeps the type it built before.
TypeNodePtr Parser::sizeofAbstractDeclaratorType(const TypeNodePtr &base, const TypeNameDecl &tn,
                                                 const std::vector<ExprPtr> &arrayDims) {
    if (!base || !tn.absDecl || !arrayDims.empty()) return nullptr;
    std::vector<DeclaratorPtr> layers;
    for (auto cur = tn.absDecl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind != Declarator::Kind::Pointer && cur->kind != Declarator::Kind::Array
            && cur->kind != Declarator::Kind::Function)
            return nullptr;
        layers.push_back(cur);
    }
    size_t topArrays = 0;
    while (topArrays < layers.size() && layers[topArrays]->kind == Declarator::Kind::Array) ++topArrays;
    std::reverse(layers.begin(), layers.begin() + topArrays);
    TypeNodePtr cur = base;
    for (size_t i = 0; i < tn.leadingPointers.size(); ++i) {
        auto p = make_ast<TypeNode>();
        p->kind = TypeNode::Kind::Pointer;
        p->pointee = cur;
        cur = p;
    }
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
        const auto &layer = *it;
        if (layer->kind == Declarator::Kind::Pointer) {
            auto p = make_ast<TypeNode>();
            p->kind = TypeNode::Kind::Pointer;
            p->pointee = cur;
            p->ptrQual = layer->ptrQual;
            cur = p;
        } else if (layer->kind == Declarator::Kind::Function) {
            auto f = make_ast<TypeNode>();
            f->kind = TypeNode::Kind::Function;
            f->element = cur;
            f->hasParamTypeList = layer->function.hasParamTypeList;
            f->isVariadic = layer->function.isVariadic;
            cur = f;
        } else {
            auto a = make_ast<TypeNode>();
            a->kind = TypeNode::Kind::Array;
            a->element = cur;
            a->arrayIsStar = layer->array.isStar;
            a->arrayIsStatic = layer->array.isStatic;
            a->arrayQual = layer->array.qual;
            if (layer->array.size.has_value()) a->sizeExpr = layer->array.size.value();
            cur = a;
        }
    }
    if (cur->kind == TypeNode::Kind::Function) return nullptr;
    return cur;
}

// #173 (D1): a type name — of sizeof, _Alignof, _Alignas, a cast, a compound
// literal, a _Generic association or __builtin_offsetof — is rejected when it
// is variably modified; diagnoseBlockScopeVMTypeName is for the callers that
// support one at block scope (#295). `dims` are the trailing abstract
// array bounds; `absDecl` is a parenthesized abstract declarator, if any (its
// function parameters are a prototype's, #296).
void Parser::diagnoseVMTypeName(const std::vector<ExprPtr> &dims, const DeclaratorPtr &absDecl) {
    for (const auto &dim : dims) {
        if (dim && !ConstExprEvaluator::isIntegerConstantExpr(dim)) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = ConstExprEvaluator::kVMTypeNotSupported;
            d.span = dim->span;
            diagnostics.push_back(std::move(d));
            return;
        }
    }
    if (diagnoseStarTypeName(absDecl)) return;   // #296 (D7)
    if (auto bad = ConstExprEvaluator::findVariablyModifiedLayer(absDecl)) {
        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = ConstExprEvaluator::kVMTypeNotSupported;
        const auto &l = bad->layer;
        d.span = (l->array.size.has_value() && *l->array.size) ? (*l->array.size)->span : absDecl->span;
        diagnostics.push_back(std::move(d));
    }
}

// #295: a type name of variably modified type is supported at block scope;
// elsewhere diagnoseVMTypeName applies. #296: a parameter type inside it is
// in a prototype, where a variable bound is treated as `[*]` (6.7.6.2p5);
// a `[*]` of the type name's own layers is not (D7).
void Parser::diagnoseBlockScopeVMTypeName(const std::vector<ExprPtr> &dims, const DeclaratorPtr &absDecl) {
    if (blockDepth == 0) { diagnoseVMTypeName(dims, absDecl); return; }
    diagnoseStarTypeName(absDecl);
}

// #296 (D7): a `[*]` of a type name's own layers, at the `*`. Returns whether
// one was reported.
bool Parser::diagnoseStarTypeName(const DeclaratorPtr &absDecl) {
    auto star = ConstExprEvaluator::findStarLayer(absDecl);
    if (!star) return false;
    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = ConstExprEvaluator::kStarOutsidePrototype;
    d.span = star->starSpan ? *star->starSpan : absDecl->span;
    diagnostics.push_back(std::move(d));
    return true;
}

// #175: complex, imaginary and atomic types are not provided (Owner decision
// 2026-10-24), so each use of their keywords is an error at the keyword:
// `_Complex` violates 6.7.2p3, the `_Atomic ( type-name )` specifier
// 6.7.2.4p2 and the `_Atomic` qualifier 6.7.3p3, all constraints. `_Imaginary`
// is not a type specifier in the 6.7.2p1 syntax at all; only annex G (G.2)
// makes it one, and wvmcc does not define __STDC_IEC_559_COMPLEX__.
void Parser::diagnoseUnsupportedTypeKeyword(const Token &kw, bool atomicSpecifier) {
    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
    const std::string k = kw.lexeme();
    if (k == "_Complex")
        d.message = "'_Complex' is not supported: wvmcc defines __STDC_NO_COMPLEX__ "
                    "and has no complex types (C17 6.7.2p3, 6.10.8.3)";
    else if (k == "_Imaginary")
        d.message = "'_Imaginary' is not supported: wvmcc does not define "
                    "__STDC_IEC_559_COMPLEX__ and has no imaginary types (C17 6.7.2p1, 6.10.8.3, G.2)";
    else
        d.message = std::string("'_Atomic' is not supported: wvmcc defines __STDC_NO_ATOMICS__ "
                    "and has no atomic types (C17 ") + (atomicSpecifier ? "6.7.2.4p2" : "6.7.3p3") + ", 6.10.8.3)";
    d.span = kw.span;
    diagnostics.push_back(std::move(d));
}

bool Parser::startsUnknownTypeName() {
    auto t = lex.peek();
    if (!t || t->kind() != TokenKind::Identifier || typedef_names.count(t->lexeme())) return false;
    const Token id = *lex.next();
    auto u = lex.peek();
    const bool typeUse = u && (u->kind() == TokenKind::Identifier
        || (u->kind() == TokenKind::Punctuator && u->lexeme() == "*"));
    lex.pushBack(id);
    return typeUse;
}

void Parser::diagnoseUnknownTypeName(DeclarationSpecifiers &specs) {
    if (!specs.typeSpecifiers.empty() || !startsUnknownTypeName()) return;
    const Token id = *lex.next();
    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = "unknown type name '" + id.lexeme() + "'";
    d.span = id.span;
    diagnostics.push_back(std::move(d));
    // Recover as `int` so the declarators that follow are parsed, not skipped.
    DeclarationSpecifiers::TypeSpecifier ts;
    ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Simple;
    ts.simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Int);
    specs.typeSpecifiers.push_back(ts);
}

// The declared identifier of a declarator, walking past pointer/array/function
// adornments to the inner Identifier. `d->id.name` alone only works for a bare
// identifier; a derived declarator like `Pair[2]` keeps the name in `inner`.
static std::string declaratorIdentName(const DeclaratorPtr &d) {
    for (auto cur = d; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind == Declarator::Kind::Identifier && !cur->id.name.empty())
            return cur->id.name;
        if (!cur->id.name.empty()) return cur->id.name;
    }
    return {};
}

// #336 ------------------------------------------------------------------------

Parser::MemspaceAttr Parser::declarationMemspace(const std::vector<GnuAttribute> &attrs,
                                                 const DeclarationSpecifiers &specs, const wvmcc::SourceSpan &at) {
    MemspaceAttr r;
    for (const auto &a : attrs) {
        if (a.name != "wvmcc_memspace") continue;
        r.present = true;
        r.value.reset();
        auto reject = [&](const std::string &msg) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = msg;
            d.span = at;
            diagnostics.push_back(std::move(d));
        };
        if (!specs.hasStorage(StorageClass::Typedef)) {
            reject("wvmcc_memspace is allowed only on a struct or union definition or on a typedef of a scalar type");
            return r;
        }
        if (a.intArgs.empty())
            reject("wvmcc_memspace requires an integer memory index");
        else if (a.intArgs.front() < 0 || a.intArgs.front() > 14)
            reject("wvmcc_memspace index must be in 0..14 (15 is the function-pointer tag)");
        else
            r.value = (uint8_t)a.intArgs.front();
    }
    return r;
}

void Parser::diagnoseClaimedTypedefList(const MemspaceAttr &claim, size_t declarators, const wvmcc::SourceSpan &at) {
    if (!claim.value || declarators <= 1) return;
    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = "a typedef with wvmcc_memspace must declare a single name";
    d.span = at;
    diagnostics.push_back(std::move(d));
}

void Parser::recordTypedef(const std::string &name, const DeclarationSpecifiers &specs, const DeclaratorPtr &declr) {
    typedef_names.insert(name);
    // #324 (G2): the name's outermost derivation is a parameter list (the
    // Function layer directly over the identifier), or it is a bare alias of
    // such a typedef-name. File scope only: a definition is at file scope,
    // and a block-scope typedef must not drop the file-scope entry.
    if (blockDepth == 0) {
        const bool bareId = declr && declr->kind == Declarator::Kind::Identifier
            && !(declr->inner.has_value() && *declr->inner)
            && !declr->function.hasParamTypeList && declr->function.params.empty()
            && declr->function.identifierList.empty()
            && !declr->array.size.has_value() && !declr->array.isStar;
        bool isFn = declr && declr->kind == Declarator::Kind::Function
            && declr->inner.has_value() && *declr->inner
            && (*declr->inner)->kind == Declarator::Kind::Identifier;
        if (bareId)
            for (const auto &ts : specs.typeSpecifiers)
                if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName
                    && function_typedefs.count(ts.text)) isFn = true;
        if (isFn) function_typedefs.insert(name);
        else function_typedefs.erase(name);
    }
    // #336: a wvmcc_memspace(N) claim on this typedef (pendingTypedefMemspace_)
    // is recorded below with the scalar type it names; a typedef that names
    // anything else cannot carry one. A name redeclared without a claim keeps
    // none from an earlier declaration.
    typedef_simple_memspace.erase(name);
    const auto claim = pendingTypedefMemspace_;
    auto rejectClaim = [&](const std::string &msg) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = msg;
        d.span = declr ? declr->span : wvmcc::SourceSpan{};
        diagnostics.push_back(std::move(d));
    };
    struct ClaimOnScalar {
        bool scalar{false};
        const std::optional<uint8_t> *claim;
        std::function<void(const std::string &)> reject;
        ~ClaimOnScalar() {
            if (*claim && !scalar)
                reject("wvmcc_memspace is allowed only on a struct or union definition or on a typedef of a scalar type");
        }
    } claimCheck{false, &claim, rejectClaim};
    auto recordClaim = [&](std::optional<uint8_t> inherited) {
        claimCheck.scalar = true;
        if (claim && inherited && *claim != *inherited)
            rejectClaim("typedef '" + name + "' is claimed for memory " + std::to_string(*claim)
                        + " but its type is already claimed for memory " + std::to_string(*inherited)
                        + " (wvmcc_memspace)");
        const auto c = claim ? claim : inherited;
        if (!c) return;
        typedef_simple_memspace[name] = *c;
        if (std::find(memspaceClaims_.begin(), memspaceClaims_.end(), *c) == memspaceClaims_.end())
            memspaceClaims_.push_back(*c);
    };
    // Only capture an underlying simple type when the declarator is a *bare*
    // identifier — no pointer/array/function adornment. A complex declarator
    // such as `(*F)(int)` keeps the Identifier kind at its root but carries the
    // adornments in `inner`/`function`/`array`, and must NOT be mistaken for a
    // scalar alias. The specifiers must also name exactly one scalar
    // type-specifier, directly (`unsigned long`) or via another simple typedef
    // (`typedef size_t my_size_t;`).
    if (!declr || declr->kind != Declarator::Kind::Identifier) return;
    // A bare identifier still carries an `inner` optional, but holding a null
    // declarator (the empty pointer prefix); a *non-null* inner means real
    // pointer/function/array adornment.
    if (declr->inner.has_value() && *declr->inner) return;
    if (declr->function.hasParamTypeList || !declr->function.params.empty()
        || !declr->function.identifierList.empty()) return;
    if (declr->array.size.has_value() || declr->array.isStar) return;
    if (specs.typeSpecifiers.size() != 1) return;
    const auto &ts = specs.typeSpecifiers.front();
    using K = DeclarationSpecifiers::TypeSpecifier::Kind;
    if (ts.kind == K::Simple) {
        typedef_simple[name] = ts.simple;
        typedef_simple_qual[name] = specs.typeQualFlags | ts.typedefQual;
        // `void` is not a scalar type; it keeps its typedef_simple entry
        // but takes no claim.
        if (std::find(ts.simple.begin(), ts.simple.end(), DeclarationSpecifiers::SimpleTypeSpecifier::Void)
            == ts.simple.end())
            recordClaim(ts.typedefMemspace);
    } else if (ts.kind == K::StructOrUnion && ts.su) {
        // `typedef struct {...} T;` — remember the aggregate so sizeof(T) can
        // resolve its layout in a constant expression.
        typedef_struct[name] = ts.su;
    } else if (ts.kind == K::TypedefName) {
        auto it = typedef_simple.find(ts.text);
        if (it != typedef_simple.end()) {
            typedef_simple[name] = it->second;
            typedef_simple_qual[name] = specs.typeQualFlags | typedef_simple_qual[ts.text];
            if (std::find(it->second.begin(), it->second.end(), DeclarationSpecifiers::SimpleTypeSpecifier::Void)
                == it->second.end()) {
                const auto im = typedef_simple_memspace.find(ts.text);
                recordClaim(im == typedef_simple_memspace.end() ? std::nullopt : std::optional<uint8_t>(im->second));
            }
        }
        auto is = typedef_struct.find(ts.text);
        if (is != typedef_struct.end()) typedef_struct[name] = is->second;
    }
}

DeclarationSpecifiers Parser::parseDeclarationSpecifiers() {
    DeclarationSpecifiers specs;
    std::vector<std::string> seenStorage; // storage-class keywords, in order (6.7.1p2)

    static const std::unordered_set<std::string> storage = {"typedef","extern","static","auto","register","_Thread_local"};
    static const std::unordered_set<std::string> typequal = {"const","volatile","restrict","_Atomic"};
    static const std::unordered_set<std::string> funcspec = {"inline","_Noreturn"};
    static const std::unordered_set<std::string> alignspec = {"_Alignas"};
    static const std::unordered_set<std::string> types = {
        "void","char","short","int","long","float","double","signed","unsigned",
        "_Bool","_Complex","_Imaginary","struct","union","enum"
    };

    auto map_simple = [](const std::string &s) -> std::optional<DeclarationSpecifiers::SimpleTypeSpecifier> {
        using S = DeclarationSpecifiers::SimpleTypeSpecifier;
        if (s == "void") return S::Void;
        if (s == "char") return S::Char;
        if (s == "short") return S::Short;
        if (s == "int") return S::Int;
        if (s == "long") return S::Long;
        if (s == "float") return S::Float;
        if (s == "double") return S::Double;
        if (s == "signed") return S::Signed;
        if (s == "unsigned") return S::Unsigned;
        if (s == "_Bool") return S::Bool;
        if (s == "_Complex") return S::Complex;
        if (s == "_Imaginary") return S::Imaginary;
        return std::nullopt;
    };

    while (auto t = lex.peek()) {
        // If identifier and it's a known typedef-name, treat as type-specifier —
        // but only when no type specifier has been collected yet. A typedef-name
        // cannot combine with another type specifier (6.7.2p2), so once a type is
        // present the identifier is the *declared name*, not a second specifier:
        //   typedef int T; typedef int T;   // 2nd `T` is the declarator (redef)
        //   int T = 3;                       // `T` shadows the typedef (an object)
        // Without this, `T` is wrongly consumed as a type-specifier, leaving the
        // declaration with no declarator ("must declare ... a declarator").
        if (t->kind() == TokenKind::Identifier) {
            if (typedef_names.count(t->lexeme()) && specs.typeSpecifiers.empty()) {
                // Special-case the builtin va_list typedef: represent as `long`
                // so the rest of the type system handles it as an i64 scalar.
                if (t->lexeme() == "__builtin_va_list") {
                    DeclarationSpecifiers::TypeSpecifier ts;
                    ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Simple;
                    ts.simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Long);
                    specs.typeSpecifiers.push_back(ts);
                    lex.next();
                    continue;
                }
                // A typedef-name that aliases a plain scalar type resolves to
                // that builtin type, so it is usable in constant expressions
                // (sizeof/_Alignof/casts/_Generic) evaluated before semantics.
                // Aggregate / pointer typedefs keep their TypedefName form and
                // are resolved later by semantic analysis.
                auto tsimple = typedef_simple.find(t->lexeme());
                if (tsimple != typedef_simple.end()) {
                    DeclarationSpecifiers::TypeSpecifier ts;
                    ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Simple;
                    ts.simple = tsimple->second;
                    if (auto q = typedef_simple_qual.find(t->lexeme()); q != typedef_simple_qual.end())
                        ts.typedefQual = q->second;
                    if (auto m = typedef_simple_memspace.find(t->lexeme()); m != typedef_simple_memspace.end())
                        ts.typedefMemspace = m->second;   // #336
                    specs.typeSpecifiers.push_back(ts);
                    lex.next();
                    continue;
                }
                // Inside a required constant expression, resolve a struct/union
                // typedef to its underlying specifier so `sizeof(T)` can compute
                // the layout. Outside that context we keep the TypedefName form
                // (codegen / semantic analysis own aggregate-typedef handling).
                auto tstruct = typedef_struct.find(t->lexeme());
                if (constExprDepth > 0 && tstruct != typedef_struct.end()) {
                    DeclarationSpecifiers::TypeSpecifier ts;
                    ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion;
                    ts.su = tstruct->second;
                    specs.typeSpecifiers.push_back(ts);
                    lex.next();
                    continue;
                }
                DeclarationSpecifiers::TypeSpecifier ts;
                ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName;
                ts.text = t->lexeme();
                specs.typeSpecifiers.push_back(ts);
                lex.next();
                continue;
            }
            // otherwise it's the start of a declarator/name
            break;
        }
        if (t->kind() != TokenKind::Keyword) break;
        const std::string s = t->lexeme();
        // storage-class specifiers
        if (storage.count(s)) {
            // 6.7.1p2 (Constraints): at most one storage-class specifier,
            // except that _Thread_local may appear with static or extern.
            // Reported at the later specifier, naming the first earlier one it
            // cannot combine with. A repeated specifier is two specifiers too.
            for (const auto& prev : seenStorage) {
                const bool tlPair = (prev == "_Thread_local") != (s == "_Thread_local")
                    && (prev == "static" || prev == "extern" || s == "static" || s == "extern");
                if (tlPair) continue;
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = prev == s
                    ? "duplicate storage-class specifier '" + s + "' (at most one is allowed)"
                    : "cannot combine with previous '" + prev + "' declaration specifier";
                d.span = t->span;
                diagnostics.push_back(std::move(d));
                break;
            }
            seenStorage.push_back(s);
            if (s == "typedef") specs.addStorage(StorageClass::Typedef);
            else if (s == "extern") specs.addStorage(StorageClass::Extern);
            else if (s == "static") specs.addStorage(StorageClass::Static);
            else if (s == "auto") specs.addStorage(StorageClass::Auto);
            else if (s == "register") specs.addStorage(StorageClass::Register);
            else if (s == "_Thread_local") specs.addStorage(StorageClass::ThreadLocal);
            lex.next();
            continue;
        }
        // type qualifiers and special-case `_Atomic(type)` form
        if (typequal.count(s)) {
            if (s == "const") { specs.addTypeQual(TypeQualifier::Const); lex.next(); continue; }
            else if (s == "volatile") { specs.addTypeQual(TypeQualifier::Volatile); lex.next(); continue; }
            else if (s == "restrict") {
                if (!specs.restrictSpan) specs.restrictSpan = lex.peek()->span;   // #254
                specs.addTypeQual(TypeQualifier::Restrict); lex.next(); continue;
            }
            else if (s == "_Atomic") {
                // Peek to see if this is the `_Atomic(type)` form (type-specifier)
                // Consume the `_Atomic` token and inspect next token.
                const Token atomicKw = *lex.next();
                const bool atomicSpecifier = lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(";
                diagnoseUnsupportedTypeKeyword(atomicKw, atomicSpecifier);   // #175: 6.7.2.4p4 tells the two forms apart
                if (atomicSpecifier) {
                    // consume '('
                    lex.next();
                    // parse an inner declaration-specifiers representing the wrapped type
                    auto innerSpecs = parseDeclarationSpecifiers();
                    // expect ')'
                    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after _Atomic(type)"; d.span = spanHere();   /* #217 */ diagnostics.push_back(std::move(d));
                    } else {
                        lex.next();
                    }
                    DeclarationSpecifiers::TypeSpecifier nts;
                    nts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Atomic;
                    // store the parsed inner specs so later passes can inspect inner tags
                    nts.atomicInner = std::make_shared<DeclarationSpecifiers>(std::move(innerSpecs));
                    specs.typeSpecifiers.push_back(std::move(nts));
                    continue;
                } else {
                    // plain qualifier form: `_Atomic` as type-qualifier
                    specs.addTypeQual(TypeQualifier::Atomic);
                    continue;
                }
            }
        }

        if (types.count(s)) {
                // Handle compound type-specifiers. Special-case struct/union/enum
                // to consume their optional name and optional braced definition.
                if (s == "struct" || s == "union" || s == "enum") {
                    if (s == "enum") {
                        auto ts = parseEnumSpecifier();
                        specs.typeSpecifiers.push_back(ts);
                        continue;
                    } else {
                        auto ts = parseStructOrUnionSpecifier();
                        specs.typeSpecifiers.push_back(ts);
                        continue;
                    }
                }

            // Collect contiguous type-specifier keywords (e.g., "unsigned long int",
            // "long double", "float _Complex") and attempt to store as simple tokens.
            std::vector<std::string> parts;
            while (auto u = lex.peek()) {
                if (u->kind() != TokenKind::Keyword) break;
                const std::string us = u->lexeme();
                if (!types.count(us)) break;
                if (us == "_Complex" || us == "_Imaginary") diagnoseUnsupportedTypeKeyword(*u);   // #175
                parts.push_back(us);
                lex.next();
            }
            if (!parts.empty()) {
                bool all_simple = true;
                std::vector<DeclarationSpecifiers::SimpleTypeSpecifier> toks;
                for (auto &p : parts) {
                    auto st = map_simple(p);
                    if (st.has_value()) toks.push_back(*st);
                    else { all_simple = false; break; }
                }
                if (all_simple) {
                    DeclarationSpecifiers::TypeSpecifier nts;
                    nts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Simple;
                    nts.simple = toks;
                    specs.typeSpecifiers.push_back(std::move(nts));
                } else {
                    std::string combined = parts[0];
                    for (size_t i = 1; i < parts.size(); ++i) { combined += " "; combined += parts[i]; }
                    DeclarationSpecifiers::TypeSpecifier nts;
                    nts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Other;
                    nts.text = combined;
                    specs.typeSpecifiers.push_back(std::move(nts));
                }
            }
            continue;
        }
        if (funcspec.count(s)) {
            if (s == "inline") specs.addFuncSpec(FunctionSpecifier::Inline);
            else if (s == "_Noreturn") specs.addFuncSpec(FunctionSpecifier::NoReturn);
            lex.next();
            continue;
        }
        if (alignspec.count(s)) {
            // 6.7.5: alignment-specifier is `_Alignas ( type-name )` or
            // `_Alignas ( constant-expression )`. The type-name form has the
            // same effect as `_Alignas(_Alignof(type-name))` (6.7.5p6), so we
            // lower it to an AlignOfExpr and store it alongside the
            // constant-expression forms in `alignExprs`.
            lex.next();
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
                lex.next();
                // Heuristic: does the operand start a type-name?
                bool isType = false;
                if (lex.peek()) {
                    auto u = lex.peek();
                    if (u->kind() == TokenKind::Keyword) {
                        static const std::unordered_set<std::string> tnames = {"void","char","short","int","long","float","double","signed","unsigned","_Bool","_Complex","_Imaginary","struct","union","enum","const","volatile","restrict","_Atomic"};
                        if (tnames.count(u->lexeme())) isType = true;
                    } else if (u->kind() == TokenKind::Identifier) {
                        if (typedef_names.count(u->lexeme())) isType = true;
                    }
                }
                if (isType) {
                    auto specs2 = parseDeclarationSpecifiers();
                    int ptrDepth = parseAbstractPointerDepth();
                    std::vector<ExprPtr> arrayDims;
                    parseAbstractArrayDims(arrayDims);
                    // #295: a block-scope `_Alignas(T[n])`; its alignment is the
                    // element's, so the bound is not evaluated (D4(c)).
                    if (!(blockDepth > 0 && ConstExprEvaluator::isBlockScopeVLATypeName(arrayDims, nullptr)))
                        diagnoseVMTypeName(arrayDims, nullptr);
                    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                        { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after type name in _Alignas"; d.span = spanHere(); diagnostics.push_back(std::move(d)); }   // #217: also at end of input
                    } else lex.next();
                    auto ae = make_ast<AlignOfExpr>();
                    if (ptrDepth > 0 || !arrayDims.empty()) {
                        ae->type = buildTypeNameNode(specs2, ptrDepth, arrayDims);
                    } else {
                        ae->typeSpecs = specs2;
                        ae->type = make_ast<TypeNode>();
                        ae->type->kind = TypeNode::Kind::Builtin; ae->type->text = "type";
                    }
                    ae->kind = Expr::Kind::AlignOf;
                    specs.alignSpec.push_back(s);
                    specs.alignExprs.push_back(ae);
                } else {
                    // parse an inner constant-expression (or arbitrary expression)
                    auto expr = parseConditionalExpression();
                    // expect ')'
                    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after _Alignas expression"; d.span = spanHere();   /* #217 */ diagnostics.push_back(std::move(d));
                    } else {
                        lex.next();
                    }
                    // record both textual placeholder and parsed expr for Semantic to evaluate
                    specs.alignSpec.push_back(s); // keep marker for legacy uses
                    specs.alignExprs.push_back(expr);
                }
            } else {
                // malformed: treat as simple spec for recovery
                specs.alignSpec.push_back(s);
            }
            continue;
        }
        if (types.count(s)) {
            // Collect contiguous type-specifier keywords and store simple tokens
            // (e.g., unsigned,long,int -> [Unsigned,Long,Int]). If the block
            // contains non-simple specifiers (e.g., struct/union/enum) fall back
            // to storing the combined string in `typeSpec`.
            std::vector<std::string> parts;
            while (auto u = lex.peek()) {
                if (u->kind() != TokenKind::Keyword && u->kind() != TokenKind::Identifier) break;
                const std::string us = u->lexeme();
                if (!types.count(us) && !(u->kind() == TokenKind::Identifier && typedef_names.count(us))) break;
                parts.push_back(us);
                lex.next();
            }
            if (!parts.empty()) {
                bool all_simple = true;
                std::vector<DeclarationSpecifiers::SimpleTypeSpecifier> toks;
                for (auto &p : parts) {
                    auto st = map_simple(p);
                    if (st.has_value()) toks.push_back(*st);
                    else {
                        all_simple = false;
                        break;
                    }
                }
                if (all_simple) {
                    DeclarationSpecifiers::TypeSpecifier nts;
                    nts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Simple;
                    nts.simple = toks;
                    specs.typeSpecifiers.push_back(std::move(nts));
                } else {
                    // fallback: keep combined textual form (struct/enum or typedef-name)
                    std::string combined = parts[0];
                    for (size_t i = 1; i < parts.size(); ++i) { combined += " "; combined += parts[i]; }
                    DeclarationSpecifiers::TypeSpecifier nts;
                    nts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Other;
                    nts.text = combined;
                    specs.typeSpecifiers.push_back(std::move(nts));
                }
            }
            continue;
        }
        // not a declaration-specifier keyword
        break;
    }
    return specs;
}

DeclarationSpecifiers::TypeSpecifier Parser::parseStructOrUnionSpecifier() {
    DeclarationSpecifiers::TypeSpecifier ts;
    ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion;
    auto su = std::make_shared<StructOrUnionSpecifier>();

    // current token should be 'struct'/'union'/'enum'
    auto kw = lex.peek();
    if (!kw) return ts;
    const std::string k = kw->lexeme();
    const SourceSpan kwSpan = kw->span;   // #218
    su->kind = (k == "struct") ? StructOrUnionSpecifier::Kind::Struct : StructOrUnionSpecifier::Kind::Union;
    // consume keyword
    lex.next();

    // #333: `struct __attribute__((...)) tag ...`, GCC's position for type
    // attributes. Only wvmcc_memspace(N) means anything here; other names are
    // accepted and ignored, as they are elsewhere.
    std::optional<uint8_t> memspace;
    std::optional<wvmcc::SourceSpan> memspaceSpan;
    if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier
        && lex.peek()->lexeme() == "__attribute__") {
        const wvmcc::SourceSpan attrSpan = lex.peek()->span;
        for (const auto& a : parseGnuAttributeSpecifierList()) {
            if (a.name != "wvmcc_memspace") continue;
            memspaceSpan = attrSpan;
            auto reject = [&](const std::string& msg) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = msg;
                d.span = attrSpan;
                diagnostics.push_back(std::move(d));
            };
            if (a.intArgs.empty()) {
                reject("wvmcc_memspace requires an integer memory index");
            } else if (a.intArgs.front() < 0 || a.intArgs.front() > 14) {
                reject("wvmcc_memspace index must be in 0..14 (15 is the function-pointer tag)");
            } else {
                memspace = (uint8_t)a.intArgs.front();
            }
        }
    }

    // optional identifier
    std::optional<std::string> tagName;
    if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) {
        tagName = lex.peek()->lexeme();
        su->name = *tagName;
        lex.next();
    }

    // optional body
    bool hasBodyNow = false;
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
        // consume '{'
        lex.next();
        hasBodyNow = true;
        su->hasBody = true;

        // parse members using helper which implements full struct-declaration-list
        // #218: the struct-declaration-list is not optional (6.7.2.1p1), so an
        // empty struct or union (`{}`, a GNU extension) is an error, at its
        // keyword as host cc reports it with -pedantic-errors. A list holding
        // only a static_assert-declaration is not empty in the syntax (that is
        // 6.7.2.1p8, no named members: undefined behaviour, no diagnostic).
        const bool emptyList = lex.peek() && lex.peek()->kind() == TokenKind::Punctuator
                               && lex.peek()->lexeme() == "}";
        su->members = parseStructDeclarationList();
        su->completedSeq = ++parseSeq_;   // #328
        if (emptyList) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = k + " with no members";
            d.span = kwSpan;
            diagnostics.push_back(std::move(d));
        }
        // consume the trailing '}' if not already consumed by helper (helper stops at '}' and consumes it)
        // parseStructDeclarationList consumes the closing '}' itself, so nothing to do here
    }

    // #333: the claim belongs to the type, so it is stated where the type is
    // defined; a bodyless reference cannot add or change one.
    if (memspaceSpan && !hasBodyNow) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "wvmcc_memspace is allowed only on a struct or union definition";
        d.span = *memspaceSpan;
        diagnostics.push_back(std::move(d));
        memspace.reset();
    }
    if (memspace) {
        su->memspace = memspace;
        if (std::find(memspaceClaims_.begin(), memspaceClaims_.end(), *memspace) == memspaceClaims_.end())
            memspaceClaims_.push_back(*memspace);
    }

    ts.su = su;
    // register or merge into tag registry if we have a tag name
    if (tagName.has_value()) {
        auto it = tag_registry.find(*tagName);
            if (it == tag_registry.end()) {
            // no prior tag: insert current specifier (may be incomplete if no body)
            tag_registry[*tagName] = su;
            tag_registry_depth[*tagName] = blockDepth;
        } else if (hasBodyNow && tag_registry_depth[*tagName] < blockDepth) {
            // 6.7.2.3p4,p5: a tag defined (with a body) in an inner scope is a
            // NEW, distinct type that shadows the outer one. Replace the
            // registry entry for the duration of this scope (restored on block
            // exit by the compound-body guard) so an inner bodyless reference
            // — e.g. `sizeof(struct tag)` — resolves to the inner type, not the
            // outer (LANG-6.7.2.3-05). ts.su already points at the new `su`.
            tag_registry[*tagName] = su;
            tag_registry_depth[*tagName] = blockDepth;
        } else {
            auto existing = it->second;
            // C 6.7.2.3p2: a tag declared with one kind (struct/union) shall not
            // be re-used with a different kind. The tag registry stores the
            // first-seen specifier, so detect the mismatch here (the just-parsed
            // `su->kind` versus the registered `existing->kind`) before merging.
            if (existing && existing->kind != su->kind) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                const char *want = su->kind == StructOrUnionSpecifier::Kind::Union ? "union" : "struct";
                const char *prev = existing->kind == StructOrUnionSpecifier::Kind::Union ? "union" : "struct";
                d.message = std::string("'") + *tagName + "' defined as wrong kind of tag ('"
                            + want + "' but previously declared as '" + prev + "')";
                if (kw) d.span = kw->span;
                diagnostics.push_back(std::move(d));
            }
            if (existing && existing->hasBody && hasBodyNow) {
                // duplicate tag definition -- move reporting to Semantic
                // leave registry unchanged
            } else if (existing && !existing->hasBody && hasBodyNow) {
                // complete previously incomplete tag: copy members into the registered specifier
                existing->hasBody = true;
                existing->members = su->members;
                existing->memspace = su->memspace;   // #333
                existing->completedSeq = su->completedSeq;   // #328
                // point ts.su to the canonical registered specifier
                ts.su = existing;
            } else {
                // keep registered specifier (either both incomplete or existing complete and new incomplete)
                ts.su = existing;
            }
        }
    }
    return ts;
}

DeclarationSpecifiers::TypeSpecifier Parser::parseEnumSpecifier() {
    DeclarationSpecifiers::TypeSpecifier ts;
    ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Enum;
    auto en = std::make_shared<DeclarationSpecifiers::TypeSpecifier::EnumSpecifier>();

    // current token should be 'enum'
    auto kw = lex.peek();
    if (!kw) return ts;
    // consume 'enum'
    lex.next();

    // optional identifier
    std::optional<std::string> tagName;
    if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) {
        tagName = lex.peek()->lexeme();
        en->name = *tagName;
        auto tagTok = lex.peek();
        lex.next();

        // C 6.7.2.3p3 constraint: `enum identifier` without an enumerator list
        // shall appear only after the type it specifies is complete (C17 N2176).
        // Catch this at parse time, where source order is visible — by Semantic
        // analysis the tag registry has already merged the reference into the
        // later definition's shared pointer, so both look like a body and the
        // error would be missed. This covers:
        //   - forward references (`enum E e;` before `enum E { A,B };`) — #241 ruling
        //   - bare enum forward declarations (`enum F;`)
        // Both are rejected at the tag token, per docs/standard/language.md row
        // LANG-6.7.2.3-03 (supported Negative).
        bool bodyFollows = lex.peek() && lex.peek()->kind() == TokenKind::Punctuator
                          && lex.peek()->lexeme() == "{";
        if (!bodyFollows) {
            auto it = enum_tag_registry.find(*tagName);
            // A tag may be present in the registry yet still incomplete — a
            // forward declaration or an earlier reference registered it with
            // no body. The constraint is on completeness, so check both.
            if (it == enum_tag_registry.end() || !it->second || !it->second->hasBody) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "use of 'enum " + *tagName + "' before its type is complete";
                d.span = tagTok->span;
                diagnostics.push_back(std::move(d));
            }
        }
    }

    // optional body
    bool hasBodyNow = false;
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
        // consume '{'
        lex.next();
        hasBodyNow = true;
        en->hasBody = true;

        // Running value for enumerators without an explicit `= expr` (6.7.2.2p3).
        long long nextEnumValue = 0;
        // parse enumerator list
        while (true) {
            auto p = lex.peek();
            if (!p) { diagnoseMissingCloseBrace(); break; }   // #203
            if (p->kind() == TokenKind::Punctuator && p->lexeme() == "}") { lex.next(); break; }

            // expect identifier
            if (p->kind() == TokenKind::Identifier) {
                DeclarationSpecifiers::TypeSpecifier::EnumSpecifier::Enumerator ev;
                ev.name = p->lexeme();
                lex.next();
                // optional '=' constant-expression
                if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "=") {
                    lex.next();
                    // Inside a function, an earlier enumerator in the value
                    // (`B = A * 5`) is folded by scope too; before #173 it was
                    // left unfolded, the value failed to evaluate and B
                    // silently took the previous value plus one.
                    ScopedFoldContext _sfc(*this);
                    ev.value = parseConditionalExpression();
                }
                // Track the enumeration constant's value so it folds in later
                // constant expressions (including subsequent enumerators that
                // reference it). An explicit `= expr` sets the running value;
                // otherwise it is the previous value plus one, starting at 0.
                {
                    long long val = nextEnumValue;
                    if (ev.value) {
                        auto v = ConstExprEvaluator::evalIntegerConstantExpr(*ev.value);
                        if (v.has_value()) val = *v;
                    }
                    // A block's enumerators stay out of the file-scope
                    // table, which outlives the block (#173).
                    if (blockDepth == 0) {
                        enum_constants[ev.name] = val;
                        // #255: collect the literals its uses fold to.
                        ev.foldedUses = std::make_shared<std::vector<ExprPtr>>();
                        file_enum_uses[ev.name] = ev.foldedUses;
                    } else {
                        block_enum_constants[ev.name] = val;
                        // #267: collect the literals its uses fold to.
                        ev.foldedUses = std::make_shared<std::vector<ExprPtr>>();
                        block_enum_uses[ev.name] = ev.foldedUses;
                    }
                    scoped_enum_constants[ev.name] = val;
                    nextEnumValue = val + 1;
                }
                en->enumerators.push_back(std::move(ev));
                // optional trailing comma
                if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
                    lex.next();
                    // allow trailing comma before '}'
                    continue;
                }
                continue;
            }
            // if something else, attempt to recover by consuming token
            lex.next();
        }
    }

    ts.en = en;
    // register or merge into enum tag registry if we have a tag name
    if (tagName.has_value()) {
        auto it = enum_tag_registry.find(*tagName);
        if (it == enum_tag_registry.end()) {
            enum_tag_registry[*tagName] = en;
        } else {
            auto existing = it->second;
            if (existing && existing->hasBody && hasBodyNow) {
                // duplicate enum tag definition - defer to Semantic
            } else if (existing && !existing->hasBody && hasBodyNow) {
                existing->hasBody = true;
                existing->enumerators = en->enumerators;
                ts.en = existing;
            } else {
                ts.en = existing;
            }
        }
    }

    return ts;
}

StructDeclarator Parser::parseStructDeclarator() {
    StructDeclarator sd;
    // optional declarator. A struct-declarator may omit the declarator only
    // for an anonymous bit-field (`: width`); otherwise parse a full
    // declarator so pointer / array / function members are handled (and, in
    // particular, so the lexer always advances — a `*p` member used to fall
    // through the old identifier-only path consuming nothing, hanging the
    // enclosing parseStructDeclarationList loop forever).
    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":")) {
        sd.declarator = parseDeclarator();
    }

    // optional bit-field width
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":") {
        lex.next();
        sd.bitfieldWidth = parseConditionalExpression();
    }
    return sd;
}

// Thread `tail` into the deepest "hole" of `chain` — i.e. the innermost
// declarator node whose `inner` is unset (or null). Used to compose a
// parenthesized sub-declarator with the suffixes/pointer-prefix that surround
// it: `void (*g)(void)` must become Identifier(g) -> Pointer -> Function, with
// the Function (trailing `(void)`) spliced beneath the inner `*`, not wrapped
// outside it. Without this, the `*` is lost and `g` is mis-parsed as a plain
// `void g(void)` prototype.
static void attachDeclaratorHole(const DeclaratorPtr& chain, const DeclaratorPtr& tail) {
    if (!chain) return;
    Declarator* cur = chain.get();
    while (cur->inner.has_value() && cur->inner.value()) cur = cur->inner.value().get();
    cur->inner = tail;
}

DeclaratorPtr Parser::parseDeclarator(bool paramListFirst) {
    DeclaratorPtr d = nullptr;

    // Span of the declarator's first token, stamped onto the finished chain
    // below. Semantic's declaration checks report against a declarator (or the
    // Declaration built from it), so without this they render as `0:0` with no
    // source line. Only `begin` is consumed by the caret renderer, and the
    // lexer exposes no "last consumed token", so `end` stays the first token's
    // end rather than the declarator's true extent.
    std::optional<wvmcc::SourceSpan> declStart;
    if (auto st = lex.peek()) declStart = st->span;

    // parse pointer sequence: '*' type-qualifier-listopt
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "*") {
        // consume '*'
        const SourceSpan star = lex.next()->span;   // #254: the layer's position
        TypeQualifier q = TypeQualifier::None;
        // optional type qualifiers
        while (lex.peek() && lex.peek()->kind() == TokenKind::Keyword) {
            const std::string k = lex.peek()->lexeme();
            if (k == "const") { q |= TypeQualifier::Const; lex.next(); continue; }
            if (k == "volatile") { q |= TypeQualifier::Volatile; lex.next(); continue; }
            if (k == "restrict") { q |= TypeQualifier::Restrict; lex.next(); continue; }
            if (k == "_Atomic") { q |= TypeQualifier::Atomic; diagnoseUnsupportedTypeKeyword(*lex.peek()); lex.next(); continue; }   // #175
            break;
        }
        auto p = make_ast<Declarator>();
        p->kind = Declarator::Kind::Pointer;
        p->ptrQual = q;
        p->starSpan = star;
        p->inner = d;
        d = p;
    }

    // direct-declarator: identifier or ( declarator ).
    //
    // For a parenthesized sub-declarator the surrounding pointer-prefix and the
    // trailing suffixes (arrays / parameter lists) group *around the inner
    // declarator's result*, so they must be threaded into the inner chain's hole
    // rather than wrapped outside it (the convention for a bare identifier). We
    // stash the pre-paren pointer prefix and splice it in last — deepest, below
    // the trailing suffixes — so e.g. `int *(*g)(void)` reads as "g: pointer to
    // function(void) returning int*".
    bool parenGrouped = false;
    DeclaratorPtr stashedPrefix = nullptr;
    if (paramListFirst) {
        // #324: no direct-declarator; the suffix loop below takes the `(`.
    } else if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) {
        auto id = make_ast<Declarator>();
        id->kind = Declarator::Kind::Identifier;
        id->id.name = lex.peek()->lexeme();
        id->span = lex.peek()->span; // the declared name, for name-specific diagnostics
        id->nameSpan = id->span;     // #240: kept when `span` is restamped below
        id->inner = d;
        lex.next();
        d = id;
    } else if (acceptPunct("(")) {
        auto inner = parseDeclarator();
        expectClose(")");   // #217
        if (inner) {
            stashedPrefix = d;   // thread the pre-paren `*`s in after suffixes
            d = inner;
            parenGrouped = true;
        } else {
            auto nd = make_ast<Declarator>();
            nd->kind = Declarator::Kind::Nested;
            nd->inner = d;
            d = nd;
            parenGrouped = true;
        }
    }

    // handle trailing suffixes: arrays and function parameter lists
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        auto p = lex.peek();
        if (p->lexeme() == "[") {
            lex.next();
            bool isStatic = false;
            TypeQualifier qual = TypeQualifier::None;
            if (lex.peek() && lex.peek()->kind() == TokenKind::Keyword && lex.peek()->lexeme() == "static") { isStatic = true; lex.next(); }
            // optional qualifiers
            while (lex.peek() && lex.peek()->kind() == TokenKind::Keyword) {
                const std::string k = lex.peek()->lexeme();
                if (k == "const") { qual |= TypeQualifier::Const; lex.next(); continue; }
                if (k == "volatile") { qual |= TypeQualifier::Volatile; lex.next(); continue; }
                if (k == "restrict") { qual |= TypeQualifier::Restrict; lex.next(); continue; }
                if (k == "_Atomic") { qual |= TypeQualifier::Atomic; diagnoseUnsupportedTypeKeyword(*lex.peek()); lex.next(); continue; }   // #175
                break;
            }
            // 6.7.6p1: `static` may also follow the qualifier list,
            // `[ type-qualifier-list static assignment-expression ]` (#174 d).
            if (!isStatic && lex.peek() && lex.peek()->kind() == TokenKind::Keyword && lex.peek()->lexeme() == "static") { isStatic = true; lex.next(); }

            // [ * ] form
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "*") {
                const SourceSpan star = lex.next()->span;   // #296: where D7 reports a misplaced [*]
                // #296 (D7): 6.7.6p1 has `[ static … assignment-expression ]`
                // and `[ type-qualifier-list(opt) * ]`, but no `static` with `*`.
                if (isStatic) {
                    wvmcc::Diagnostic sd; sd.severity = wvmcc::Diagnostic::Severity::Error;
                    sd.message = "expected an expression after 'static' in an array declarator; "
                                 "'[*]' cannot follow 'static' (C17 6.7.6p1)";
                    sd.span = star;
                    diagnostics.push_back(std::move(sd));
                }
                expectClose("]");   // #217
                auto arr = make_ast<Declarator>();
                arr->kind = Declarator::Kind::Array;
                arr->array.isStar = true;
                arr->starSpan = star;
                arr->array.isStatic = isStatic;
                arr->array.qual = qual;
                if (parenGrouped) attachDeclaratorHole(d, arr);
                else { arr->inner = d; d = arr; }
                continue;
            }

            std::optional<ExprPtr> size;
            if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "]")) {
                ScopedFoldContext _sfc(*this);
                size = parseConditionalExpression();
            }
            expectClose("]");   // #217
            auto arr = make_ast<Declarator>();
            arr->kind = Declarator::Kind::Array;
            arr->array.size = size;
            arr->array.isStatic = isStatic;
            arr->array.qual = qual;
            if (parenGrouped) attachDeclaratorHole(d, arr);
            else { arr->inner = d; d = arr; }
            continue;
        } else if (p->lexeme() == "(") {
            lex.next();
            std::vector<Parameter> params;
            std::vector<std::string> idlist;
            bool hasParamTypeList = false;
            bool isVariadic = false;

            if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                // `...` before any named parameter is illegal in C.
                if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "...") {
                    wvmcc::Diagnostic d;
                    d.severity = wvmcc::Diagnostic::Severity::Error;
                    d.message = "'...' requires at least one named parameter";
                    d.span = lex.peek()->span;
                    diagnostics.push_back(std::move(d));
                    lex.next(); // consume to recover
                }
                // heuristics: if it starts with a type keyword or a typedef-name treat as parameter-type-list
                // #175: so is an unknown type name (`undeclared_t x`), which an
                // identifier list cannot contain.
                if (lex.peek() && (lex.peek()->kind() == TokenKind::Keyword || (lex.peek()->kind() == TokenKind::Identifier && typedef_names.count(lex.peek()->lexeme())) || startsUnknownTypeName())) {
                    hasParamTypeList = true;
                    // Function prototype scope (6.2.1p4): a parameter hides an
                    // enumeration constant of the same name in the parameters
                    // after it, so in `(int N, int a[N])` the bound is the
                    // parameter, not the constant (#173). Restored at `)`.
                    EnumScopeGuard _enumGuard{*this};
                    ++paramListDepth;
                    struct ParamListDepthGuard { int &d; ~ParamListDepthGuard() { --d; } } _pldGuard{paramListDepth};
                    while (true) {
                        auto pspecs = parseDeclarationSpecifiers();
                        diagnoseUnknownTypeName(pspecs);   // #175
                        Parameter param;
                        param.specifiers = pspecs;
                        // `[` starts an abstract array declarator (`int [1]`,
                        // 6.7.6.3; #191), as `*` starts an abstract pointer.
                        if (lex.peek() && (lex.peek()->kind() == TokenKind::Identifier || (lex.peek()->kind() == TokenKind::Punctuator && (lex.peek()->lexeme() == "(" || lex.peek()->lexeme() == "*" || lex.peek()->lexeme() == "[")) )) {
                            param.declarator = parseDeclarator();
                        } else {
                            param.declarator = nullptr; // abstract-declarator not implemented
                        }
                        if (param.declarator) hideEnumConstant(declaratorIdentName(param.declarator));
                        params.push_back(param);
                        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
                            lex.next();
                            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "...") {
                                lex.next();
                                isVariadic = true;
                                if (lex.peek() && !(lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                                    wvmcc::Diagnostic d;
                                    d.severity = wvmcc::Diagnostic::Severity::Error;
                                    d.message = "'...' must be the last parameter";
                                    d.span = lex.peek()->span;
                                    diagnostics.push_back(std::move(d));
                                }
                                break;
                            }
                            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")") break;
                            continue;
                        }
                        break;
                    }
                } else {
                    // identifier-list (K&R style)
                    while (true) {
                        if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) {
                            idlist.push_back(lex.peek()->lexeme());
                            lex.next();
                        } else {
                            break;
                        }
                        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
                            lex.next();
                            continue;
                        }
                        break;
                    }
                }
            }

            expectClose(")");   // #217
            auto fn = make_ast<Declarator>();
            fn->kind = Declarator::Kind::Function;
            fn->function.params = params;
            fn->function.hasParamTypeList = hasParamTypeList;
            fn->function.isVariadic = isVariadic;
            fn->function.identifierList = idlist;
            if (parenGrouped) attachDeclaratorHole(d, fn);
            else { fn->inner = d; d = fn; }
            continue;
        } else break;
    }

    // Splice the pre-paren pointer prefix in beneath the trailing suffixes
    // (deepest), so it qualifies the inner declarator's result type.
    if (parenGrouped && stashedPrefix) attachDeclaratorHole(d, stashedPrefix);

    // Stamp the whole declarator's start onto the outermost node — the one
    // callers reach as `declaration->declarator`. Nested nodes keep whatever
    // they were given (the identifier node carries the declared name's span).
    if (d && declStart) d->span = *declStart;

    return d;
}

std::shared_ptr<ExternalDecl::StaticAssert> Parser::parseStaticAssertNode() {
    // Caller has verified the next token is the `_Static_assert` keyword.
    lex.next(); // consume keyword
    if (!acceptPunct("(")) {
        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "expected '(' after _Static_assert";
        if (lex.peek()) d.span = lex.peek()->span;
        diagnostics.push_back(std::move(d));
        // recover: skip to next ';'
        while (lex.peek() && !(lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";")) lex.next();
        if (lex.peek()) lex.next();
        return nullptr;
    }

    // The controlling expression is a required constant expression: enum
    // constants fold here even inside a function body (see ConstExprContext).
    ExprPtr expr;
    { ConstExprContext _cec(*this); expr = parseConditionalExpression(); }
    if (!(lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==",")) {
        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "expected ',' in _Static_assert";
        if (lex.peek()) d.span = lex.peek()->span;
        diagnostics.push_back(std::move(d));
    } else {
        lex.next();
    }

    ExprPtr msgExpr = nullptr;
    if (lex.peek() && lex.peek()->kind() == TokenKind::StringLiteral) {
        auto tok = *lex.next();
        auto sl = make_ast<StringLiteral>();
        sl->span = tok.span; sl->value = tok.lexeme(); sl->kind = Expr::Kind::String;
        msgExpr = sl;
    } else {
        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "expected string literal in _Static_assert";
        if (lex.peek()) d.span = lex.peek()->span;
        diagnostics.push_back(std::move(d));
    }

    if (!(lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==")")) {
        { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after _Static_assert"; d.span = spanHere(); diagnostics.push_back(std::move(d)); }   // #217: also at end of input
    } else {
        lex.next();
    }

    if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();

    auto sa = make_ast<ExternalDecl::StaticAssert>();
    sa->span = expr ? expr->span : SourceSpan{};
    sa->expr = expr;
    sa->message = msgExpr;
    // Parser-level evaluation to preserve existing parser tests: evaluate the
    // controlling constant-expression here and diagnose a failed/non-constant
    // assertion. (The semantic pass re-checks with full symbol-table context.)
    auto val = ConstExprEvaluator::evalIntegerConstantExpr(expr);
    if (!val.has_value()) {
        // #81: defer a `sizeof`/`_Alignof` of a *declared object* (e.g.
        // `sizeof arr`, `sizeof(a)/sizeof(a[0])`) — the parser-time evaluator
        // has no symbol table, but the semantic pass re-checks with one. Only
        // reject here when no such operand is present (a genuinely non-constant
        // expression like a bare variable).
        if (!ConstExprEvaluator::dependsOnUnresolvedSizeof(expr)) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "_Static_assert requires an integer constant expression";
            if (expr) d.span = expr->span;
            diagnostics.push_back(std::move(d));
        }
    } else if (*val == 0) {
        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
        std::string tmsg = "static assertion failed";
        if (msgExpr && msgExpr->kind == Expr::Kind::String) {
            auto sl = std::dynamic_pointer_cast<StringLiteral>(msgExpr);
            if (sl) tmsg = std::string("static assertion failed: ") + sl->value;
        }
        d.message = tmsg;
        if (expr) d.span = expr->parenSpan.value_or(expr->span);   // #219: at its `(`, as host cc
        diagnostics.push_back(std::move(d));
    }
    return std::static_pointer_cast<ExternalDecl::StaticAssert>(sa);
}

void Parser::diagnoseMissingCloseBrace() {
    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = "expected '}'";
    if (auto at = lex.endOfInput()) d.span = wvmcc::SourceSpan{*at, *at};
    diagnostics.push_back(std::move(d));
}

std::optional<wvmcc::SourceSpan> Parser::spanHere() {
    if (auto t = lex.peek()) return t->span;
    if (auto at = lex.endOfInput()) return wvmcc::SourceSpan{*at, *at};
    return std::nullopt;
}

ExprPtr Parser::closeParenthesized(const ExprPtr &inner, const SourceSpan &lparen) {
    SourceSpan rparen = lex.peek() ? lex.peek()->span : lparen;
    if (expectClose(")") && inner)   // #217
        inner->parenSpan = SourceSpan{lparen.begin, rparen.end};
    return inner;
}

bool Parser::expectClose(const std::string& p) {
    if (acceptPunct(p)) return true;
    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = "expected '" + p + "'";
    d.span = spanHere();
    diagnostics.push_back(std::move(d));
    return false;
}

std::vector<StructMember> Parser::parseStructDeclarationList() {
    std::vector<StructMember> members;
    // expect that '{' has already been consumed by caller
    while (true) {
        auto p = lex.peek();
        if (!p) { diagnoseMissingCloseBrace(); break; }   // #203
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "}") { lex.next(); break; }

        // A static_assert-declaration is a struct-declaration (C17 6.7.2.1).
        // It declares no member; parse and evaluate it, then move on. (Handling
        // it here is also what keeps the loop advancing — `_Static_assert` is
        // not a specifier, so falling through would consume nothing and spin.)
        if (p->kind() == TokenKind::Keyword && p->lexeme() == "_Static_assert") {
            parseStaticAssertNode();
            continue;
        }

        // GNU attributes on a member, in the file-scope positions (before the
        // specifiers, between them and the declarator) plus after each
        // struct-declarator (so after a bit-field width too). Unknown names
        // are accepted and ignored; the wvmcc_* placement attributes mean
        // nothing on a member and are rejected as on a non-typedef object.
        // Returns whether an attribute specifier was present.
        auto takeMemberAttrs = [&]() -> bool {
            auto t = lex.peek();
            if (!t || t->kind() != TokenKind::Identifier || t->lexeme() != "__attribute__") return false;
            const wvmcc::SourceSpan attrSpan = t->span;
            for (const auto& a : parseGnuAttributeSpecifierList()) {
                std::string msg;
                if (a.name == "wvmcc_memspace")
                    msg = "wvmcc_memspace is allowed only on a struct or union definition or on a typedef of a scalar type";
                else if (a.name == "wvmcc_memidx")
                    msg = "wvmcc_memidx is allowed only on a file-scope declaration";
                else
                    continue;
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = msg;
                d.span = attrSpan;
                diagnostics.push_back(std::move(d));
            }
            return true;
        };
        // Skip to the member's `;` (consumed) or the closing `}` (left for
        // the loop).
        auto skipToMemberEnd = [&]() {
            while (auto t = lex.peek()) {
                if (t->kind() == TokenKind::Punctuator && t->lexeme() == ";") { lex.next(); break; }
                if (t->kind() == TokenKind::Punctuator && t->lexeme() == "}") break;
                lex.next();
            }
        };

        takeMemberAttrs();

        // parse specifiers
        const SourceSpan memberStart = lex.peek() ? lex.peek()->span : p->span;   // #252
        auto memberSpecs = parseDeclarationSpecifiers();
        diagnoseUnknownTypeName(memberSpecs);   // #175: `undeclared_t m;`

        // attributes between the specifiers and the declarator. #154: one
        // *between* two specifiers (`unsigned __attribute__((x)) long z;`)
        // is not an accepted position, as at file scope.
        const std::optional<wvmcc::SourceSpan> midAttrSpan =
            lex.peek() ? std::optional<wvmcc::SourceSpan>(lex.peek()->span) : std::nullopt;
        if (takeMemberAttrs() && lex.peek()) {
            const auto next = *lex.peek();
            static const std::unordered_set<std::string> declSpecKeywords = {
                "typedef","extern","static","auto","register","_Thread_local",
                "const","volatile","restrict","_Atomic","inline","_Noreturn","_Alignas",
                "void","char","short","int","long","float","double","signed","unsigned",
                "_Bool","_Complex","_Imaginary","struct","union","enum"
            };
            const bool continuesSpecifiers =
                (next.kind() == TokenKind::Keyword && declSpecKeywords.count(next.lexeme())) ||
                (next.kind() == TokenKind::Identifier && memberSpecs.typeSpecifiers.empty() &&
                 typedef_names.count(next.lexeme()));
            if (continuesSpecifiers) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "attribute specifier is not allowed between declaration specifiers";
                d.span = midAttrSpan;
                d.hint = "place __attribute__((...)) before the declaration specifiers, after them, or after the declarator";
                diagnostics.push_back(std::move(d));
                skipToMemberEnd();
                continue;
            }
        }

        // if next is ';' -> anonymous member with no declarators
        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ";") {
            lex.next();
            StructMember m;
            m.specifiers = memberSpecs;
            members.push_back(std::move(m));
            continue;
        }

        // otherwise parse struct-declarator-list
        StructMember m;
        m.specifiers = memberSpecs;
        m.span = memberStart;
        while (true) {
            StructDeclarator sd = parseStructDeclarator();
            m.declarators.push_back(std::move(sd));
            takeMemberAttrs();   // after the declarator / bit-field width

            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
                lex.next();
                continue;
            }
            break;
        }

        // require terminating ';'. A token none of the parses above consumes
        // (`int z );`, `int z = 3;`, the `)` left by an unparsed
        // `__attribute__((...))`) used to stay put, so every iteration consumed
        // nothing and the loop spun forever. Report it once and skip to the
        // `;` (consumed) or the closing `}` (left for the loop), as #327 does
        // for block-scope declarations, so each iteration makes progress.
        bool strayReported = false;
        while (auto t = lex.peek()) {
            if (t->kind() == TokenKind::Punctuator && t->lexeme() == ";") { lex.next(); break; }
            if (t->kind() == TokenKind::Punctuator && t->lexeme() == "}") break;
            if (!strayReported) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "expected ';' at end of member declaration";
                d.span = t->span;
                diagnostics.push_back(std::move(d));
                strayReported = true;
            }
            lex.next();
        }

        m.parseSeq = ++parseSeq_;   // #328: after any tag its specifiers define
        members.push_back(std::move(m));
    }
    return members;
}

bool Parser::acceptPunct(const std::string &p) {
    auto t = lex.peek();
    if (t && t->kind() == TokenKind::Punctuator && t->lexeme() == p) {
        lex.next();
        return true;
    }
    return false;
}

TranslationUnitPtr Parser::parseTranslationUnit() {
    auto tu = make_ast<TranslationUnit>();
    while (lex.peek() != std::nullopt) {
        // parse external declaration; on error we recover and continue
        auto ext = parseExternalDecl();
        if (ext) tu->externals.push_back(ext);
        // A multi-declarator declaration (`int a, b;`) yields extra nodes
        // queued during the call above — flush them in source order.
        for (auto& pend : pendingExternals_) tu->externals.push_back(pend);
        pendingExternals_.clear();
    }
    tu->memspaceClaims = memspaceClaims_;
    return tu;
}

ExternalDeclPtr Parser::parseExternalDecl() {
    // optional GCC __attribute__((...)) before the declaration-specifiers
    auto gnuAttrs = parseGnuAttributeSpecifierList();
    // gather specifiers (keywords like 'int', 'static', etc.)
    auto specs = parseDeclarationSpecifiers();
    diagnoseUnknownTypeName(specs);   // #175: `undeclared_t *p;`
    // attributes may also appear between declaration-specifiers and declarator
    std::optional<wvmcc::SourceSpan> midAttrSpan;
    if (auto p = lex.peek(); p && p->kind() == TokenKind::Identifier && p->lexeme() == "__attribute__") {
        midAttrSpan = p->span;
    }
    {
        auto more = parseGnuAttributeSpecifierList();
        gnuAttrs.insert(gnuAttrs.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    }
    // #154: an attribute *between* declaration specifiers (`extern
    // __attribute__((...)) int x;`) is not one of the accepted positions. The
    // specifier loop stops at `__attribute__`, the block above then takes it
    // as the post-specifier attribute, and the specifier that follows lands
    // where a declarator is expected — the fallback below reported that token
    // ("unexpected token 'int'") and never mentioned the attribute. Name the
    // real cause at the attribute, then recover the same way.
    if (midAttrSpan && lex.peek()) {
        const auto next = *lex.peek();
        static const std::unordered_set<std::string> declSpecKeywords = {
            "typedef","extern","static","auto","register","_Thread_local",
            "const","volatile","restrict","_Atomic","inline","_Noreturn","_Alignas",
            "void","char","short","int","long","float","double","signed","unsigned",
            "_Bool","_Complex","_Imaginary","struct","union","enum"
        };
        const bool continuesSpecifiers =
            (next.kind() == TokenKind::Keyword && declSpecKeywords.count(next.lexeme())) ||
            (next.kind() == TokenKind::Identifier && specs.typeSpecifiers.empty() &&
             typedef_names.count(next.lexeme()));
        if (continuesSpecifiers) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "attribute specifier is not allowed between declaration specifiers";
            d.span = *midAttrSpan;
            d.hint = "place __attribute__((...)) before the declaration specifiers, after them, or after the declarator";
            diagnostics.push_back(std::move(d));
            while (auto p = lex.peek()) {
                if (p->kind() == TokenKind::Punctuator && p->lexeme() == ";") { lex.next(); break; }
                if (p->kind() == TokenKind::Punctuator && p->lexeme() == "{") break;
                lex.next();
            }
            return nullptr;
        }
    }

    // Handle _Static_assert (C 6.7.10): create a StaticAssert external node so
    // semantic checks can evaluate the constant-expression with TU context.
    if (lex.peek() && lex.peek()->kind() == TokenKind::Keyword && lex.peek()->lexeme() == "_Static_assert") {
        auto sa = parseStaticAssertNode();
        if (!sa) return nullptr; // malformed (missing '('); already recovered
        auto ext = make_ast<ExternalDecl>();
        ext->span = sa->span;
        ext->decl = sa;
        return ext;
    }

    // Try to parse an optional declarator (may be null for declarations like "struct S;")
    DeclaratorPtr decl = nullptr;
    // Only attempt to parse a declarator if next token could start one
    if (lex.peek()) {
        if (lex.peek()->kind() == TokenKind::Identifier || (lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") || (lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "*")) {
            decl = parseDeclarator();
        }
    }
    // attributes may also appear after the declarator (before initializer or ';')
    {
        auto more = parseGnuAttributeSpecifierList();
        gnuAttrs.insert(gnuAttrs.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    }
    // #336: a wvmcc_memspace(N) in any of the three positions claims the
    // typedef-name(s) this declaration introduces (recordTypedef).
    const auto memspaceClaim = declarationMemspace(
        gnuAttrs, specs, decl ? decl->span : (lex.peek() ? lex.peek()->span : wvmcc::SourceSpan{}));
    pendingTypedefMemspace_ = memspaceClaim.value;
    struct PendingClaimReset {
        std::optional<uint8_t> &p;
        ~PendingClaimReset() { p.reset(); }
    } pendingClaimReset{pendingTypedefMemspace_};

    // Early constraint check: storage-class specifiers 'auto' and 'register' are invalid
    // in external declarations (C standard 6.9). Emit parser diagnostics (constraint).
    if (specs.hasStorage(StorageClass::Auto) || specs.hasStorage(StorageClass::Register)) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        if (specs.hasStorage(StorageClass::Auto)) d.message = "storage-class specifier 'auto' is not allowed in external declarations";
        else d.message = "storage-class specifier 'register' is not allowed in external declarations";
        // span: use declarator span if available, else current token
        if (decl && decl->span.begin.line) d.span = decl->span;
        else if (lex.peek()) d.span = lex.peek()->span;
        diagnostics.push_back(std::move(d));
    }

    // If we parsed a declarator and it (or its nested form) is a function declarator,
    // determine whether this is a function definition (followed by '{') or a prototype/declaration.
    std::string name;
    if (decl) {
        // find the identifier in nested declarator chain
        auto cur = decl;
        while (cur) {
            if (cur->kind == Declarator::Kind::Identifier && !cur->id.name.empty()) { name = cur->id.name; break; }
            cur = cur->inner.has_value() ? *cur->inner : nullptr;
        }
    }

    // Helper: find if declarator chain contains a Function kind
    auto containsFunction = [&](const DeclaratorPtr &dptr)->bool {
        auto cur = dptr;
        while (cur) {
            if (cur->kind == Declarator::Kind::Function) return true;
            cur = cur->inner.has_value() ? *cur->inner : nullptr;
        }
        return false;
    };

    // #324 (G2): `F g { … }` with F a typedef of function type. 6.9.1p2: the
    // declarator of a function definition must itself give the function type
    // (footnote 162: it cannot be inherited from a typedef). Report it at the
    // name and parse the body, so that it does not end in a cascade.
    if (decl && decl->kind == Declarator::Kind::Identifier && !containsFunction(decl)
        && lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
        bool viaFunctionTypedef = false;
        for (const auto &ts : specs.typeSpecifiers)
            if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName
                && function_typedefs.count(ts.text)) viaFunctionTypedef = true;
        if (viaFunctionTypedef) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "function definition declares '" + name
                + "' with a typedef of function type; the declarator must have a parameter list (C17 6.9.1p2)";
            d.span = decl->nameSpan.value_or(decl->span);
            diagnostics.push_back(std::move(d));
            (void)parseFunctionDef(specs, decl);   // consume the body
            return nullptr;
        }
    }

    if (decl && containsFunction(decl)) {
        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
            auto f = parseFunctionDef(specs, decl);
            if (!f) return nullptr;
            f->gnuAttributes = std::move(gnuAttrs);
            auto ext = make_ast_with_span<ExternalDecl>(f->span);
            ext->decl = f;

            // duplicate internal definition check for 'static' functions
            if (!name.empty() && specs.hasStorage(StorageClass::Static)) {
                auto it = internal_definitions.find(name);
                bool is_definitive = true; // function definition is definitive
                if (it != internal_definitions.end()) {
                    // if previous was definitive, this is a duplicate internal definition -> emit parser constraint diagnostic
                    if (it->second.second) {
                        wvmcc::Diagnostic dd;
                        dd.severity = wvmcc::Diagnostic::Severity::Error;
                        dd.message = "duplicate internal definition of '" + name + "' in translation unit";
                        dd.span = f->span;
                        diagnostics.push_back(std::move(dd));
                    }
                    it->second = std::make_pair(f->span, true);
                } else {
                    internal_definitions[name] = std::make_pair(f->span, true);
                }
            }

            return ext;
        } else if ([&]{
                // Old-style (K&R) function definition (C 6.11.7): a function
                // declarator with an identifier-list, followed by parameter
                // declarations and a body.
                DeclaratorPtr knrFn = nullptr;
                for (auto cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr)
                    if (cur->kind == Declarator::Kind::Function
                        && !cur->function.identifierList.empty()) { knrFn = cur; break; }
                if (!knrFn) return false;
                auto u = lex.peek();
                if (!u) return false;
                static const std::unordered_set<std::string> declStart = {
                    "void","char","short","int","long","float","double","signed",
                    "unsigned","_Bool","struct","union","enum","const","volatile",
                    "restrict","register","auto","_Atomic"};
                if (u->kind() == TokenKind::Keyword) return declStart.count(u->lexeme()) != 0;
                if (u->kind() == TokenKind::Identifier) return typedef_names.count(u->lexeme()) != 0;
                return false;
            }()) {
            // Locate the identifier-list function declarator.
            DeclaratorPtr knrFn;
            for (auto cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr)
                if (cur->kind == Declarator::Kind::Function
                    && !cur->function.identifierList.empty()) { knrFn = cur; break; }
            // Parse the parameter declaration list (`int a; int b;`) → name -> type.
            std::unordered_map<std::string, Parameter> knrTypes;
            auto startsDecl = [&]() -> bool {
                auto u = lex.peek();
                if (!u) return false;
                static const std::unordered_set<std::string> ks = {
                    "void","char","short","int","long","float","double","signed",
                    "unsigned","_Bool","struct","union","enum","const","volatile",
                    "restrict","register","auto","_Atomic"};
                if (u->kind() == TokenKind::Keyword) return ks.count(u->lexeme()) != 0;
                if (u->kind() == TokenKind::Identifier) return typedef_names.count(u->lexeme()) != 0;
                return false;
            };
            while (startsDecl()) {
                auto pspecs = parseDeclarationSpecifiers();
                while (true) {
                    auto pdecl = parseDeclarator();
                    std::string pname;
                    for (auto c = pdecl; c; c = c->inner.has_value() ? *c->inner : nullptr)
                        if (c->kind == Declarator::Kind::Identifier && !c->id.name.empty()) { pname = c->id.name; break; }
                    if (!pname.empty()) { Parameter p; p.specifiers = pspecs; p.declarator = pdecl; knrTypes[pname] = p; }
                    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") { lex.next(); continue; }
                    break;
                }
                acceptPunct(";");
            }
            // Build the parameter list from the identifier-list; an undeclared
            // identifier defaults to int (old-style rules).
            std::vector<Parameter> params;
            for (const auto& id : knrFn->function.identifierList) {
                auto it = knrTypes.find(id);
                if (it != knrTypes.end()) { params.push_back(it->second); continue; }
                Parameter p;
                DeclarationSpecifiers::TypeSpecifier ts;
                ts.kind = DeclarationSpecifiers::TypeSpecifier::Kind::Simple;
                ts.simple.push_back(DeclarationSpecifiers::SimpleTypeSpecifier::Int);
                p.specifiers.typeSpecifiers.push_back(ts);
                auto idd = make_ast<Declarator>();
                idd->kind = Declarator::Kind::Identifier;
                idd->id.name = id;
                p.declarator = idd;
                params.push_back(p);
            }
            knrFn->function.params = params;
            knrFn->function.hasParamTypeList = true;
            auto f = parseFunctionDef(specs, decl);
            if (!f) return nullptr;
            f->gnuAttributes = std::move(gnuAttrs);
            auto ext = make_ast_with_span<ExternalDecl>(f->span);
            ext->decl = f;
            return ext;
        } else {
                // Function declarator not followed by '{' → prototype/declaration.
                // Still an init-declarator-list (`int f(void), x;`), so emit one
                // ExternalDecl per declarator (first returned, rest queued).
                auto decls = parseInitDeclaratorList(specs, decl);
                if (decls.empty()) return nullptr;
                diagnoseClaimedTypedefList(memspaceClaim, decls.size(), decls[1 % decls.size()]->span);
                ExternalDeclPtr firstExt = nullptr;
                for (size_t i = 0; i < decls.size(); ++i) {
                    auto& d = decls[i];
                    if (i == 0) d->gnuAttributes = std::move(gnuAttrs);
                    auto ext = make_ast_with_span<ExternalDecl>(d->span);
                    ext->decl = d;
                    if (i == 0) firstExt = ext;
                    else pendingExternals_.push_back(ext);
                }
                return firstExt;
        }
    }

    // if there was no declarator and the next token is a semicolon, treat as declaration with no declarator
    if (!decl && lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ";") {
        auto d = parseDeclaration(specs, "");
        if (!d) return nullptr;
        d->gnuAttributes = std::move(gnuAttrs);
        auto ext = make_ast_with_span<ExternalDecl>(d->span);
        ext->decl = d;
        return ext;
    }

    // otherwise, if we have a declarator (non-function) treat as declaration.
    // A multi-declarator declaration (`int a, b;`) yields one ExternalDecl per
    // init-declarator: the first is returned, the rest queued in pendingExternals_.
    if (decl) {
        auto decls = parseInitDeclaratorList(specs, decl);
        if (decls.empty()) return nullptr;
        diagnoseClaimedTypedefList(memspaceClaim, decls.size(), decls[1 % decls.size()]->span);
        ExternalDeclPtr firstExt = nullptr;
        for (size_t i = 0; i < decls.size(); ++i) {
            auto& d = decls[i];
            if (i == 0) d->gnuAttributes = std::move(gnuAttrs);
            // For object declarations with internal linkage (static): tentative/definitive semantics
            std::string nm = d->declarator ? d->declarator->id.name : std::string();
            if (!nm.empty() && specs.hasStorage(StorageClass::Static)) {
                bool is_definitive = d->initializer.has_value();
                auto it = internal_definitions.find(nm);
                if (is_definitive) {
                    // if previously definitive, emit duplicate internal definition error (constraint-level)
                    if (it != internal_definitions.end() && it->second.second) {
                        wvmcc::Diagnostic dd;
                        dd.severity = wvmcc::Diagnostic::Severity::Error;
                        dd.message = "duplicate internal definition of '" + nm + "' in translation unit";
                        dd.span = d->span;
                        diagnostics.push_back(std::move(dd));
                        it->second = std::make_pair(d->span, true);
                    } else if (it != internal_definitions.end()) {
                        it->second = std::make_pair(d->span, true);
                    } else {
                        internal_definitions[nm] = std::make_pair(d->span, true);
                    }
                } else {
                    if (it == internal_definitions.end()) internal_definitions[nm] = std::make_pair(d->span, false);
                }
            }

            auto ext = make_ast_with_span<ExternalDecl>(d->span);
            ext->decl = d;
            if (i == 0) firstExt = ext;
            else pendingExternals_.push_back(ext);
        }
        return firstExt;
    }

    // fallback recovery: emit a diagnostic and synchronize to the next ';'
    auto t = lex.next();
    if (!t) return nullptr;
    wvmcc::Diagnostic d;
    d.severity = wvmcc::Diagnostic::Severity::Error;
    d.message = "unexpected token '" + t->lexeme() + "' in translation unit, synchronizing";
    d.span = t->span;
    diagnostics.push_back(std::move(d));

    // consume until a semicolon or EOF to recover to a likely next external decl
    while (auto p = lex.peek()) {
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == ";") { lex.next(); break; }
        // stop before a '{' so higher-level logic can still detect function bodies if applicable
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "{") break;
        lex.next();
    }

    // return nullptr to indicate nothing valid parsed here (caller will continue)
    return nullptr;
}

FunctionDefPtr Parser::parseFunctionDef(const DeclarationSpecifiers& specs, const DeclaratorPtr &decl) {
    if (!acceptPunct("{")) return nullptr;
    auto f = make_ast<FunctionDef>();
    f->specifiers = specs;
    f->declarator = decl;

    // Extract params from the function-kind declarator in the chain
    for (auto cur = decl; cur; cur = cur->inner.has_value() ? *cur->inner : nullptr) {
        if (cur->kind == Declarator::Kind::Function) {
            f->params = cur->function.params;
            f->isVariadic = cur->function.isVariadic;
            break;
        }
    }

    // initialize per-function parsing state
    labels_in_current_function.clear();
    gotos_in_current_function.clear();
    stmt_context_stack.clear();
    current_function_specs = specs;
    // Walk the declarator chain: any Pointer layer between the outer Function
    // layer and the inner Identifier means the return type is a pointer.
    current_function_returns_pointer = false;
    for (auto cur = f->declarator; cur; cur = cur->inner.value_or(nullptr)) {
        if (cur->kind == Declarator::Kind::Pointer) {
            current_function_returns_pointer = true;
            break;
        }
        if (!cur->inner.has_value()) break;
    }
    // A parameter's scope is the function body (6.2.1p4), so a parameter
    // hides an enumeration constant of the same name there (#173). The guard
    // restores the outer view once the body is parsed.
    EnumScopeGuard _enumGuard{*this};
    for (const auto &prm : f->params) hideEnumConstant(declaratorIdentName(prm.declarator));
    f->body = parseCompoundBody();
    // 6.8.6.1p1: the identifier in a goto shall name a label located somewhere
    // in the enclosing function. Labels have function scope, so they are all
    // known once the body has been parsed.
    for (const auto& [label, span] : gotos_in_current_function) {
        if (!labels_in_current_function.count(label)) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "use of undeclared label '" + label + "'";
            d.span = span;
            diagnostics.push_back(std::move(d));
        }
    }
    // clear current function speculative state
    current_function_specs.reset();
    current_function_returns_pointer = false;
    return f;
}

DeclarationPtr Parser::parseDeclaration(const DeclarationSpecifiers& specs, const std::string &name) {
    auto decl = make_ast<Declaration>();
    decl->specifiers = specs;
    // The declarator is synthesized from a bare name here, so there is no
    // declarator token to take a span from; the token at hand is the closest
    // location available, and without it Semantic reports this declaration at 0:0.
    if (auto st = lex.peek()) decl->span = st->span;
    if (!name.empty()) {
        auto d = make_ast<Declarator>();
        d->id.name = name;
        d->span = decl->span;
        decl->declarator = d;
    }

    while (auto p = lex.peek()) {
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == ";") { lex.next(); break; }
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "=") {
            // initializer: could be an assignment-expression or a braced initializer-list
            lex.next();
            decl->initializer = parseInitializer();
            while (auto q = lex.peek()) { if (q->kind()==TokenKind::Punctuator && q->lexeme()==";") { lex.next(); break; } lex.next(); }
            break;
        }
        lex.next();
    }
    // If this declaration introduces a typedef-name, record it for future
    // recognition in `parseDeclarationSpecifiers()`.
    if (specs.hasStorage(StorageClass::Typedef)) {
        if (auto tdName = declaratorIdentName(decl->declarator); decl->declarator && !tdName.empty()) {
            recordTypedef(tdName, specs, decl->declarator);
        }
    }

    // Constraint C 6.7.2.2: a declaration (other than static_assert)
    // shall declare at least a declarator, a tag (struct/union with members),
    // or the members of an enumeration. Emit a parser-level diagnostic
    // if none of these are present.
    bool hasTagWithMembers = false;
    for (const auto &ts : decl->specifiers.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
            if (ts.su) { hasTagWithMembers = true; break; }
        }
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) {
            if (ts.en) { hasTagWithMembers = true; break; }
        }
    }
    if (!decl->declarator && !hasTagWithMembers) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "declaration must declare at least a declarator, a tag, or enum members";
        d.message += " (typeSpecifiers=" + std::to_string(decl->specifiers.typeSpecifiers.size()) + ")";
        d.span = decl->span;
        diagnostics.push_back(std::move(d));
    }

    return decl;
}

DeclarationPtr Parser::parseDeclaration(const DeclarationSpecifiers& specs, const DeclaratorPtr &declr) {
    auto decl = make_ast<Declaration>();
    decl->specifiers = specs;
    if (declr) { decl->declarator = declr; decl->span = declr->span; }
    else if (auto st = lex.peek()) decl->span = st->span;

    while (auto p = lex.peek()) {
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == ";") { lex.next(); break; }
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "=") {
            // initializer: could be an assignment-expression or a braced initializer-list
            lex.next();
            decl->initializer = parseInitializer();
            // consume until semicolon for simple recovery (initializer parser consumes balanced braces)
            while (auto q = lex.peek()) { if (q->kind()==TokenKind::Punctuator && q->lexeme()==";") { lex.next(); break; } lex.next(); }
            break;
        }
        lex.next();
    }
    if (specs.hasStorage(StorageClass::Typedef)) {
        if (auto tdName = declaratorIdentName(decl->declarator); decl->declarator && !tdName.empty()) {
            recordTypedef(tdName, specs, decl->declarator);
        }
    }
    // Constraint C 6.7.2.2: require declarator/tag/enum-members for declarations
    bool hasTagWithMembers2 = false;
    for (const auto &ts : decl->specifiers.typeSpecifiers) {
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion) {
            if (ts.su) { hasTagWithMembers2 = true; break; }
        }
        if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) {
            if (ts.en) { hasTagWithMembers2 = true; break; }
        }
    }
    if (!decl->declarator && !hasTagWithMembers2) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "declaration must declare at least a declarator, a tag, or enum members";
        d.span = decl->span;
        diagnostics.push_back(std::move(d));
    }

    return decl;
}

std::vector<DeclarationPtr> Parser::parseInitDeclaratorList(const DeclarationSpecifiers& specs,
                                                            const DeclaratorPtr &first) {
    std::vector<DeclarationPtr> out;
    DeclaratorPtr cur = first;
    while (true) {
        auto decl = make_ast<Declaration>();
        decl->specifiers = specs;
        decl->declarator = cur;
        if (cur) decl->span = cur->span; // else Semantic's checks report at 0:0
        // The declared name's scope begins just after its declarator
        // (6.2.1p7), so from here on it hides any enumeration constant of the
        // same name — in its own initializer and in later declarators too.
        if (cur) hideEnumConstant(declaratorIdentName(cur));
        // optional `= initializer` (assignment-expression or brace-list; both
        // stop at a top-level comma, so they don't swallow the next declarator)
        if (auto p = lex.peek(); p && p->kind() == TokenKind::Punctuator && p->lexeme() == "=") {
            lex.next();
            decl->initializer = parseInitializer();
        }
        // a declared typedef-name must be recognized for later declarations
        if (auto tdName = declaratorIdentName(decl->declarator);
            specs.hasStorage(StorageClass::Typedef) && decl->declarator && !tdName.empty()) {
            recordTypedef(tdName, specs, decl->declarator);
        }
        out.push_back(std::move(decl));

        auto p = lex.peek();
        if (p && p->kind() == TokenKind::Punctuator && p->lexeme() == ",") {
            lex.next();                 // consume ',' and parse the next declarator
            cur = parseDeclarator();
            if (!cur) break;
            continue;
        }
        break;
    }
    // consume the terminating ';' (skip any stray tokens up to it for recovery)
    // #327: a stray token there is a syntax error, reported once per declaration.
    bool strayReported = false;
    while (auto p = lex.peek()) {
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == ";") { lex.next(); break; }
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "}") break; // don't cross block end
        if (!strayReported) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "expected ';' after declaration";
            d.span = p->span;
            diagnostics.push_back(std::move(d));
            strayReported = true;
        }
        lex.next();
    }
    return out;
}

std::vector<BlockItemPtr> Parser::parseCompoundBody() {
    // Track block nesting so enum-constant folding is confined to file scope,
    // where an identifier naming an enum constant cannot also be a variable
    // (they share the ordinary namespace). Inside a function body a local may
    // shadow an enum constant, so we leave such identifiers for scope-aware
    // resolution in semantic analysis / codegen.
    ++blockDepth;
    struct DepthGuard { int &d; ~DepthGuard() { --d; } } _depthGuard{blockDepth};
    // Scoped typedef shadowing (6.2.3p1 / 6.7.8p3): a name declared in this block
    // — a local typedef, or an object shadowing an outer typedef-name — changes
    // typedef-name recognition only within the block. Snapshot the typedef
    // registries on entry and restore them on exit so the outer meaning of any
    // shadowed/added name is recovered. Without this, `{ int T = 3; }` declared
    // where `typedef int T;` is in scope would leave `T` un-shadowed (so a later
    // `T = T + 1;` misparses as a declaration), and a block-local typedef would
    // leak out of its scope.
    struct TypedefScopeGuard {
        Parser &p;
        std::unordered_set<std::string> names;
        std::unordered_map<std::string, std::vector<DeclarationSpecifiers::SimpleTypeSpecifier>> simple;
        std::unordered_map<std::string, std::shared_ptr<StructOrUnionSpecifier>> structs;
        std::unordered_map<std::string, TypeQualifier> simpleQual;
        std::unordered_map<std::string, uint8_t> simpleMemspace;   // #336
        ~TypedefScopeGuard() {
            p.typedef_names = std::move(names);
            p.typedef_simple = std::move(simple);
            p.typedef_struct = std::move(structs);
            p.typedef_simple_qual = std::move(simpleQual);
            p.typedef_simple_memspace = std::move(simpleMemspace);
        }
    } _tdGuard{*this, typedef_names, typedef_simple, typedef_struct, typedef_simple_qual, typedef_simple_memspace};
    // Scoped struct/union/enum tag shadowing (6.7.2.3p4,p5): snapshot the tag
    // registries on block entry and restore them on exit, so a tag (re)declared
    // inside this block does not leak out and the outer tag's meaning is
    // recovered after the block.
    struct TagScopeGuard {
        Parser &p;
        std::unordered_map<std::string, std::shared_ptr<StructOrUnionSpecifier>> tags;
        std::unordered_map<std::string, int> depths;
        std::unordered_map<std::string, std::shared_ptr<DeclarationSpecifiers::TypeSpecifier::EnumSpecifier>> enums;
        ~TagScopeGuard() {
            p.tag_registry = std::move(tags);
            p.tag_registry_depth = std::move(depths);
            p.enum_tag_registry = std::move(enums);
        }
    } _tagGuard{*this, tag_registry, tag_registry_depth, enum_tag_registry};
    // Enumeration constants declared in this block, and names this block
    // declares that hide outer ones, last only until the block ends (#173).
    EnumScopeGuard _enumGuard{*this};
    std::vector<BlockItemPtr> body;
    // Forward-progress guard (#92): some malformed or not-yet-supported
    // constructs cause a statement-parsing path to return without consuming any
    // token (e.g. a stray operator left after a partially-parsed expression).
    // The loop would then re-attempt the same token forever and hang the
    // compiler. Track the lexer's consumed-token count across iterations; if an
    // iteration made no progress, emit a single diagnostic and skip a token so
    // parsing always terminates. (Source offsets can't be used here — they are
    // not unique across macro expansion / includes.)
    std::size_t prevConsumed = lex.consumed();
    bool sawPrev = false;
    while (true) {
        auto p = lex.peek();
        if (!p) { diagnoseMissingCloseBrace(); break; }   // #203
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "}") { lex.next(); break; }

        if (sawPrev && lex.consumed() == prevConsumed) {
            wvmcc::Diagnostic d;
            d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "unexpected token '" + p->lexeme() + "'";
            d.span = p->span;
            diagnostics.push_back(std::move(d));
            lex.next();
            sawPrev = false;
            continue;
        }
        prevConsumed = lex.consumed();
        sawPrev = true;

        // Nested compound statement (block, 6.8.2). Without this the leading '{'
        // falls through to the expression-statement path below, which cannot
        // parse it and desyncs the whole translation unit. parseStmt builds the
        // CompoundStmt (and recurses through parseCompoundBody).
        if (p->kind() == TokenKind::Punctuator && p->lexeme() == "{") {
            StmtPtr st = parseStmt();
            auto bi = make_ast<BlockItem>();
            bi->item = st;
            body.push_back(bi);
            continue;
        }

        if (p->kind() == TokenKind::Keyword && p->lexeme() == "return") {
            lex.next();
            auto rs = make_ast<ReturnStmt>();
            rs->span = p->span;
            auto returnExpr = parseExpression();
            // `return;` (no expression) leaves parseExpression with nullptr.
            // Don't wrap nullptr in the optional or downstream checks will
            // think we have an expression that's been silently lost.
            if (returnExpr) rs->value = returnExpr;
            if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
            // validate return vs function return type if available
            if (current_function_specs.has_value()) {
                bool funcVoid = false;
                for (auto &ts : current_function_specs->typeSpecifiers) {
                    if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) {
                        for (auto &st : ts.simple) {
                            if (st == DeclarationSpecifiers::SimpleTypeSpecifier::Void) funcVoid = true;
                        }
                    }
                }
                // `void *f(...)` returns a pointer-to-void, not void.
                if (current_function_returns_pointer) funcVoid = false;
                if (rs->value.has_value() && funcVoid) {
                    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "return with expression in function returning void"; d.span = rs->span; diagnostics.push_back(std::move(d));
                }
                if (!rs->value.has_value() && !funcVoid) {
                    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "return without expression in non-void function"; d.span = rs->span; diagnostics.push_back(std::move(d));
                }
            }
            auto bi = make_ast<BlockItem>();
            rs->kind = Stmt::Kind::Return;
            bi->item = std::static_pointer_cast<Stmt>(rs);
            body.push_back(bi);
            continue;
        }

        // case / default labels (only valid inside switch but we parse them here).
        // The label itself and its sub-statement are built by parseStmt, which
        // is also the path taken when one label directly follows another
        // (`case 1: case 2: stmt;` — 6.8.1, an empty labeled-statement).
        if (p->kind() == TokenKind::Keyword && (p->lexeme() == "case" || p->lexeme() == "default")) {
            StmtPtr st = parseStmt();
            auto bi = make_ast<BlockItem>();
            bi->item = st;
            body.push_back(bi);
            continue;
        }

        // _Static_assert as block item (C17 §6.8.2)
        if (p->kind() == TokenKind::Keyword && p->lexeme() == "_Static_assert") {
            auto sa = parseStaticAssertNode();
            if (sa) {
                auto bi = make_ast<BlockItem>();
                bi->item = sa;
                body.push_back(bi);
            }
            continue;
        }

        if (p->kind() == TokenKind::Keyword || p->kind() == TokenKind::Identifier) {
            // attempt to parse declaration specifiers; if none found, treat as statement
            auto specs = parseDeclarationSpecifiers();
            if (!specs.empty()) {
                diagnoseUnknownTypeName(specs);   // #175: `typedef undeclared_t alias_t;`
                // #336: attributes between the declaration specifiers and the
                // declarator, as at file scope (`typedef uint64_t
                // __attribute__((wvmcc_memspace(4))) W;`).
                std::vector<GnuAttribute> declrAttrs = parseGnuAttributeSpecifierList();
                DeclaratorPtr maybeDeclr = nullptr;
                if (lex.peek() && (lex.peek()->kind() == TokenKind::Identifier || (lex.peek()->kind() == TokenKind::Punctuator && (lex.peek()->lexeme() == "(" || lex.peek()->lexeme() == "*")))) {
                    maybeDeclr = parseDeclarator();
                }
                // #323: attributes after the declarator, as at file scope, so
                // Semantic sees a block-scope wvmcc_memidx (and rejects it).
                if (maybeDeclr) {
                    auto more = parseGnuAttributeSpecifierList();
                    declrAttrs.insert(declrAttrs.end(), std::make_move_iterator(more.begin()),
                                      std::make_move_iterator(more.end()));
                }
                // #336: the typedef-name(s) declared here take a wvmcc_memspace(N) claim.
                const auto memspaceClaim = declarationMemspace(
                    declrAttrs, specs, maybeDeclr ? maybeDeclr->span : (lex.peek() ? lex.peek()->span : wvmcc::SourceSpan{}));
                pendingTypedefMemspace_ = memspaceClaim.value;
                struct PendingClaimReset {
                    std::optional<uint8_t> &p;
                    ~PendingClaimReset() { p.reset(); }
                } pendingClaimReset{pendingTypedefMemspace_};
                // Type-only declaration (e.g. `struct S { … };`) keeps the old
                // single-node path; a declarator starts an init-declarator-list
                // so `int x, y;` yields one BlockItem per declarator.
                if (!maybeDeclr) {
                    auto decl = parseDeclaration(specs, maybeDeclr);
                    if (decl && !declrAttrs.empty()) decl->gnuAttributes = std::move(declrAttrs);
                    auto bi = make_ast<BlockItem>();
                    bi->item = decl;
                    body.push_back(bi);
                    continue;
                }
                auto blockDecls = parseInitDeclaratorList(specs, maybeDeclr);
                if (!blockDecls.empty())
                    diagnoseClaimedTypedefList(memspaceClaim, blockDecls.size(), blockDecls[1 % blockDecls.size()]->span);
                for (auto& decl : blockDecls) {
                    if (!declrAttrs.empty() && decl) decl->gnuAttributes = std::move(declrAttrs);
                    auto bi = make_ast<BlockItem>();
                    bi->item = decl;
                    // An object/function declaration whose name matches an
                    // outer typedef-name shadows it for the rest of this block
                    // (6.2.3p1). Drop it from the typedef registries so later
                    // uses parse as ordinary identifiers; the TypedefScopeGuard
                    // restores it on block exit. (Local typedefs are added by
                    // parseInitDeclaratorList and are likewise scoped by the
                    // guard.)
                    if (!specs.hasStorage(StorageClass::Typedef) && decl && decl->declarator
                        && !decl->declarator->id.name.empty()) {
                        const std::string &nm = decl->declarator->id.name;
                        typedef_names.erase(nm);
                        typedef_simple.erase(nm);
                        typedef_simple_qual.erase(nm);
                        typedef_simple_memspace.erase(nm);   // #336
                        typedef_struct.erase(nm);
                    }
                    // C 6.7.9 constraint 5: if declaration has block scope and the identifier has
                    // external linkage, the declaration shall have no initializer. Block-scope
                    // `static` gives the identifier no linkage (C 6.2.2p6), so initializers are
                    // permitted (and are evaluated once on first call).
                    if (decl && decl->initializer.has_value() && specs.hasStorage(StorageClass::Extern)) {
                        wvmcc::Diagnostic diag;
                        diag.severity = wvmcc::Diagnostic::Severity::Error;
                        diag.message = "declaration at block scope with external linkage shall not have an initializer";
                        diag.span = decl->span;
                        diagnostics.push_back(std::move(diag));
                    }
                    body.push_back(bi);
                }
                continue;
            }
            // if we started with a keyword and no declaration specifiers were parsed,
            // it is likely a statement keyword (if/switch/for/while/return/etc.).
            if (p->kind() == TokenKind::Keyword) {
                StmtPtr st = parseStmt();
                auto bi = make_ast<BlockItem>();
                bi->item = st;
                body.push_back(bi);
                continue;
            }

            // fall through to statement handling when specs was empty (identifiers handled below)
        }

        // handle labeled-statement: identifier ':' statement
        if (p->kind() == TokenKind::Identifier) {
            // lookahead for ':'
            auto idtok = *lex.next();
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":") {
                // it's a label
                lex.next(); // consume ':'
                // parse the sub-statement
                StmtPtr sub = parseStmt();
                auto ls = make_ast<LabelStmt>();
                ls->name = idtok.lexeme();
                ls->stmt = sub;
                ls->span = idtok.span;
                ls->kind = Stmt::Kind::Label;
                // 6.8.1p3: a label name shall be unique within its function.
                if (!labels_in_current_function.insert(ls->name).second) {
                    wvmcc::Diagnostic d;
                    d.severity = wvmcc::Diagnostic::Severity::Error;
                    d.message = "duplicate label '" + ls->name + "' in function";
                    d.span = idtok.span;
                    diagnostics.push_back(std::move(d));
                }
                auto bi = make_ast<BlockItem>();
                bi->item = std::static_pointer_cast<Stmt>(ls);
                body.push_back(bi);
                continue;
            }
            // Not a label: give the identifier back and parse the statement as
            // the expression statement below, as parseStmt does, so it gets
            // the full precedence and associativity of 6.5 (#185) and the
            // enumeration-constant fold in parsePrimary (#173).
            lex.pushBack(idtok);
        }

        // default: expression statement
        auto expr = parseExpression();
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        auto es = make_ast<ExprStmt>();
        es->expr = expr;
        es->kind = Stmt::Kind::Expr;
        es->span = expr ? expr->span : SourceSpan{};
        auto bi = make_ast<BlockItem>();
        bi->item = std::static_pointer_cast<Stmt>(es);
        body.push_back(bi);
    }
    return body;
}

StmtPtr Parser::parseStmt() {
    auto p = lex.peek();
    if (!p) return nullptr;
    // compound-statement
    if (p->kind() == TokenKind::Punctuator && p->lexeme() == "{") {
        // consume '{'
        lex.next();
        auto cs = make_ast<CompoundStmt>();
        cs->items = parseCompoundBody();
        cs->kind = Stmt::Kind::Compound;
        return std::static_pointer_cast<Stmt>(cs);
    }

    // empty statement ';'
    if (p->kind() == TokenKind::Punctuator && p->lexeme() == ";") {
        lex.next();
        auto s = make_ast<Stmt>();
        s->kind = Stmt::Kind::Empty;
        return s;
    }

    // return statement
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "return") {
        lex.next();
        auto rs = make_ast<ReturnStmt>();
        rs->span = p->span;
        rs->value = parseExpression();
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        rs->kind = Stmt::Kind::Return;
        return std::static_pointer_cast<Stmt>(rs);
    }

    // if statement
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "if") {
        lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected '(' after if"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        ExprPtr cond = parseExpression();
        expectClose(")");   // #217
        StmtPtr thenS = parseStmt();
        std::optional<StmtPtr> elseS;
        if (lex.peek() && lex.peek()->kind() == TokenKind::Keyword && lex.peek()->lexeme() == "else") {
            lex.next();
            elseS = parseStmt();
        }
        auto ifs = make_ast<IfStmt>();
        ifs->cond = cond;
        ifs->thenStmt = thenS;
        ifs->elseStmt = elseS;
        ifs->kind = Stmt::Kind::If;
        ifs->span = cond ? cond->span : SourceSpan{};
        return std::static_pointer_cast<Stmt>(ifs);
    }

    // switch statement
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "switch") {
        lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected '(' after switch"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        ExprPtr cond = parseExpression();
        expectClose(")");   // #217
        // push switch context so case/default checks work
        stmt_context_stack.push_back(Stmt::Kind::Switch);
        StmtPtr body = parseStmt();
        stmt_context_stack.pop_back();
        auto ss = make_ast<SwitchStmt>();
        ss->cond = cond;
        ss->body = body;
        ss->kind = Stmt::Kind::Switch;
        ss->span = cond ? cond->span : SourceSpan{};
        return std::static_pointer_cast<Stmt>(ss);
    }

    // while
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "while") {
        lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected '(' after while"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        ExprPtr cond = parseExpression();
        expectClose(")");   // #217
        stmt_context_stack.push_back(Stmt::Kind::While);
        StmtPtr body = parseStmt();
        stmt_context_stack.pop_back();
        auto ws = make_ast<WhileStmt>();
        ws->cond = cond;
        ws->body = body;
        ws->kind = Stmt::Kind::While;
        ws->span = cond ? cond->span : SourceSpan{};
        return std::static_pointer_cast<Stmt>(ws);
    }

    // do-while
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "do") {
        lex.next();
        stmt_context_stack.push_back(Stmt::Kind::DoWhile);
        StmtPtr body = parseStmt();
        stmt_context_stack.pop_back();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Keyword && lex.peek()->lexeme() == "while")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected 'while' after do body"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected '(' after while"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        ExprPtr cond = parseExpression();
        expectClose(")");   // #217
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        auto ds = make_ast<DoWhileStmt>();
        ds->body = body;
        ds->cond = cond;
        ds->kind = Stmt::Kind::DoWhile;
        ds->span = cond ? cond->span : SourceSpan{};
        return std::static_pointer_cast<Stmt>(ds);
    }

    // for
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "for") {
        lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected '(' after for"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        auto fs = make_ast<ForStmt>();
        // A for statement is a block (6.8.5p5): a name its clause-1 declares
        // hides an enumeration constant only until the statement ends (#173).
        EnumScopeGuard _enumGuard{*this};
        // clause-1: either declaration or expressionopt
        if (lex.peek() && (lex.peek()->kind() == TokenKind::Keyword || lex.peek()->kind() == TokenKind::Identifier)) {
            auto specs = parseDeclarationSpecifiers();
            if (!specs.empty()) {
                // A full declaration (6.8.5p3), parsed as at block scope: any
                // declarator (`*p`, `a[2]`, `*const t`) and an init-declarator
                // list, one Declaration per declarator (#174 c). Hiding an
                // enumeration constant of the same name happens per declarator
                // in parseInitDeclaratorList.
                DeclaratorPtr first = nullptr;
                if (lex.peek() && (lex.peek()->kind() == TokenKind::Identifier
                                   || (lex.peek()->kind() == TokenKind::Punctuator
                                       && (lex.peek()->lexeme() == "(" || lex.peek()->lexeme() == "*")))) {
                    first = parseDeclarator();
                }
                std::vector<DeclarationPtr> decls;
                if (first) decls = parseInitDeclaratorList(specs, first);
                else decls.push_back(parseDeclaration(specs, first));
                for (auto& decl : decls) {
                    auto bi = make_ast<BlockItem>();
                    bi->item = decl;
                    fs->init.push_back(bi);
                }
            } else {
                // expressionopt
                if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ";")) {
                    auto expr = parseExpression();
                    auto es = make_ast<ExprStmt>(); es->expr = expr; es->kind = Stmt::Kind::Expr; es->span = expr?expr->span:SourceSpan{};
                    auto bi = make_ast<BlockItem>(); bi->item = std::static_pointer_cast<Stmt>(es);
                    fs->init.push_back(bi);
                }
                if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") {
                    lex.next();
                }
            }
        } else {
            // #210: an expression clause-1 that starts with neither a keyword
            // nor an identifier (`(void)n`, `(n) = 0`, `++n`, `*p = 0`, `0`,
            // `-n`), or an empty one. 6.8.5.3 puts no limit on how the
            // expression starts.
            if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ";")) {
                auto expr = parseExpression();
                auto es = make_ast<ExprStmt>(); es->expr = expr; es->kind = Stmt::Kind::Expr; es->span = expr?expr->span:SourceSpan{};
                auto bi = make_ast<BlockItem>(); bi->item = std::static_pointer_cast<Stmt>(es);
                fs->init.push_back(bi);
            }
            if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        }

        // expression-2 (condition) optional
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ";")) {
            fs->cond = parseExpression();
        }
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();

        // expression-3 (step) optional
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
            fs->step = parseExpression();
        }
        expectClose(")");   // #217
        stmt_context_stack.push_back(Stmt::Kind::For);
        fs->body = parseStmt();
        stmt_context_stack.pop_back();
        fs->kind = Stmt::Kind::For;
        fs->span = fs->body ? fs->body->span : SourceSpan{};
        return std::static_pointer_cast<Stmt>(fs);
    }

    // break
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "break") {
        lex.next();
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        // ensure we're inside a loop or switch
        bool ok = false;
        for (auto it = stmt_context_stack.rbegin(); it != stmt_context_stack.rend(); ++it) {
            if (*it == Stmt::Kind::While || *it == Stmt::Kind::For || *it == Stmt::Kind::DoWhile || *it == Stmt::Kind::Switch) { ok = true; break; }
        }
        if (!ok) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "'break' not inside loop or switch"; if (p) d.span = p->span; diagnostics.push_back(std::move(d));
        }
        auto b = make_ast<BreakStmt>(); b->kind = Stmt::Kind::Break; return std::static_pointer_cast<Stmt>(b);
    }

    // continue
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "continue") {
        lex.next();
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        bool ok = false;
        for (auto it = stmt_context_stack.rbegin(); it != stmt_context_stack.rend(); ++it) {
            if (*it == Stmt::Kind::While || *it == Stmt::Kind::For || *it == Stmt::Kind::DoWhile) { ok = true; break; }
        }
        if (!ok) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "'continue' not inside a loop"; if (p) d.span = p->span; diagnostics.push_back(std::move(d));
        }
        auto c = make_ast<ContinueStmt>(); c->kind = Stmt::Kind::Continue; return std::static_pointer_cast<Stmt>(c);
    }

    // goto
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "goto") {
        const SourceSpan gotoSpan = p->span;   // #297: diagnosed at the keyword
        lex.next();
        std::string label;
        SourceSpan labspan{};
        if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) { label = lex.peek()->lexeme(); labspan = lex.peek()->span; lex.next(); }
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        // record goto for later validation
        gotos_in_current_function.push_back({label, labspan});
        auto g = make_ast_with_span<GotoStmt>(gotoSpan); g->label = label; g->kind = Stmt::Kind::Goto; return std::static_pointer_cast<Stmt>(g);
    }

    // case / default labels in statement position (6.8.1). A label's
    // sub-statement is itself a statement, so `case 1: case 2: stmt;` and
    // `case 1: default: stmt;` nest here — the empty labeled-statement idiom
    // for grouping values. parseCompoundBody delegates both forms to this path.
    if (p->kind() == TokenKind::Keyword && p->lexeme() == "case") {
        const SourceSpan caseSpan = p->span;   // #297
        lex.next();
        // parse constant/conditional expression (enum constants fold here
        // even at block scope — see ConstExprContext).
        ExprPtr val;
        { ConstExprContext _cec(*this); val = parseConditionalExpression(); }
        // expect ':'
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ':' after case expression"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        // ensure we're inside a switch
        bool inSwitch = false;
        for (auto it = stmt_context_stack.rbegin(); it != stmt_context_stack.rend(); ++it) { if (*it == Stmt::Kind::Switch) { inSwitch = true; break; } }
        if (!inSwitch) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "'case' label not within a switch"; d.span = p->span; diagnostics.push_back(std::move(d));
        }
        // parse the statement following the case label
        StmtPtr sub = parseStmt();
        auto cs = make_ast<CaseStmt>();
        cs->value = val;
        cs->stmt = sub;
        cs->kind = Stmt::Kind::Case;
        cs->span = val ? val->span : SourceSpan{};
        cs->keywordSpan = caseSpan;
        return std::static_pointer_cast<Stmt>(cs);
    }

    if (p->kind() == TokenKind::Keyword && p->lexeme() == "default") {
        const SourceSpan defaultSpan = p->span;   // #297
        // ensure we're inside a switch
        bool inSwitch = false;
        for (auto it = stmt_context_stack.rbegin(); it != stmt_context_stack.rend(); ++it) { if (*it == Stmt::Kind::Switch) { inSwitch = true; break; } }
        if (!inSwitch) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "'default' label not within a switch"; d.span = p->span; diagnostics.push_back(std::move(d));
        }
        lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ':' after default"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();
        StmtPtr sub = parseStmt();
        auto ds = make_ast<DefaultStmt>();
        ds->stmt = sub;
        ds->kind = Stmt::Kind::Default;
        ds->span = sub ? sub->span : SourceSpan{};
        ds->keywordSpan = defaultSpan;
        return std::static_pointer_cast<Stmt>(ds);
    }

    // labeled-statement in sub-statement position (6.8.1): `ident : statement`,
    // e.g. a chained label `L1: L2: stmt` or `if (c) L: stmt;`. Needs two
    // tokens of lookahead — consume the identifier and push it back when no
    // ':' follows, so the expression fallback below re-reads it unchanged.
    if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) {
        auto idtok = *lex.next();
        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":") {
            lex.next(); // consume ':'
            auto ls = make_ast<LabelStmt>();
            ls->name = idtok.lexeme();
            ls->span = idtok.span;
            ls->kind = Stmt::Kind::Label;
            // 6.8.1p3: a label name shall be unique within its function.
            if (!labels_in_current_function.insert(ls->name).second) {
                wvmcc::Diagnostic d;
                d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "duplicate label '" + ls->name + "' in function";
                d.span = idtok.span;
                diagnostics.push_back(std::move(d));
            }
            ls->stmt = parseStmt();
            return std::static_pointer_cast<Stmt>(ls);
        }
        lex.pushBack(idtok);
    }

    // fallback: expression statement
    {
        auto expr = parseExpression();
        if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==";") lex.next();
        auto es = make_ast<ExprStmt>();
        es->expr = expr;
        es->span = expr ? expr->span : SourceSpan{};
        es->kind = Stmt::Kind::Expr;
        return std::static_pointer_cast<Stmt>(es);
    }
}



// Simple primary expression parser: integer, identifier, string
// An identifier in an expression: an enumeration constant visible here is
// folded to an integer literal, anything else becomes an IdentifierExpr.
// parsePrimary and the expression-statement path in parseCompoundBody (which
// consumes a leading identifier to rule out a label) both come here, so an
// enumerator at the start of a statement folds like any other use (#173).
ExprPtr Parser::identifierOrEnumConstant(const Token &tok) {
    // An enumeration constant has type int and is itself an integer
    // constant (6.4.4.3 / 6.6p6). Fold it to its value so it is usable in
    // constant expressions (_Static_assert, case labels, array bounds)
    // that are evaluated before semantic analysis runs.
    auto ec = enum_constants.find(tok.lexeme());
    // Inside a function or a parameter list, an array bound or an
    // enumerator's value folds an enumeration constant by scope (#173):
    // scoped_enum_constants drops a name a local declaration or a
    // parameter has hidden, so `int N = 5; int a[N];` and
    // `int f(int N, int a[2][N])` keep N a variable.
    // An enumerator declared in a block (#173) folds wherever it is in
    // scope, so its value never depends on codegen's file-scope table.
    std::optional<long long> folded;
    if (scopedFoldActive()) {
        auto sc = scoped_enum_constants.find(tok.lexeme());
        if (sc != scoped_enum_constants.end()) folded = sc->second;
    } else if (auto be = block_enum_constants.find(tok.lexeme()); blockDepth > 0 && be != block_enum_constants.end()) {
        folded = be->second;
    } else if ((blockDepth == 0 || constExprDepth > 0) && ec != enum_constants.end()) {
        folded = ec->second;
    }
    if (folded.has_value()) {
        auto il = make_ast<IntegerLiteral>();
        il->span = tok.span;
        il->value = *folded;
        il->raw = tok.lexeme();
        il->isUnsigned = false;
        il->kind = Expr::Kind::Integer;
        // #267: a block enumerator's value may be recomputed by the semantic
        // pass, which then rewrites this literal.
        if (blockDepth > 0 && block_enum_constants.count(tok.lexeme())) {
            auto bu = block_enum_uses.find(tok.lexeme());
            if (bu != block_enum_uses.end() && bu->second) bu->second->push_back(il);
        } else if (auto fu = file_enum_uses.find(tok.lexeme()); fu != file_enum_uses.end() && fu->second) {
            // #255: likewise for a file-scope enumerator.
            fu->second->push_back(il);
        }
        return il;
    }
    auto id = make_ast<IdentifierExpr>();
    id->span = tok.span;
    id->name = tok.lexeme();
    id->kind = Expr::Kind::Ident;
    return id;
}

ExprPtr Parser::parsePrimary() {
    auto t = lex.peek();
    if (!t) return nullptr;
    if (t->kind() == TokenKind::IntegerConstant) {
        auto tok = *lex.next();
        auto il = make_ast<IntegerLiteral>();
        il->span = tok.span;
        il->raw = tok.lexeme();
        // Prefer the lexer's already-resolved value: it parsed the constant
        // with the correct base (0x hex, leading-0 octal) and stripped any
        // u/l suffix. The std::stoll fallback defaults to base 10 and would
        // truncate "0xff" to 0 (reads "0", stops at 'x'); base 0 lets it
        // auto-detect the radix for the rare path where the variant is absent.
        if (auto* itok = std::get_if<IntegerToken>(&tok.v)) {
            // 6.4.8p4 / 6.4.4.1p6: a pp-number that is not a valid integer
            // constant, or whose value fits no integer type, violates a
            // constraint — diagnose instead of silently folding to a wrong
            // value (stoull's prefix-parse or the overflow fallback).
            if (itok->info.malformed) {
                wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "invalid integer constant '" + il->raw + "'"; d.span = tok.span;
                diagnostics.push_back(std::move(d));
            } else if (itok->info.resolved == IntegerInfo::ResolvedType::None) {
                wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "integer constant '" + il->raw + "' is too large for any integer type (6.4.4.1p6)";
                d.span = tok.span;
                diagnostics.push_back(std::move(d));
            }
            il->value = (std::int64_t)itok->info.value;
            // Carry the lexer-resolved signedness so the constant-expression
            // evaluator can apply unsigned semantics (6.4.4.1p5). The resolved
            // type already accounts for both an explicit u/U suffix and a value
            // too large for the signed candidate types.
            using RT = IntegerInfo::ResolvedType;
            switch (itok->info.resolved) {
                case RT::UnsignedInt:
                case RT::UnsignedLong:
                case RT::UnsignedLongLong:
                    il->isUnsigned = true;
                    break;
                default:
                    il->isUnsigned =
                        (itok->info.flags & IntegerInfo::FLAG_UNSIGNED) != 0;
                    break;
            }
            // Carry the resolved integer-conversion rank so type-sensitive
            // constant contexts (e.g. `_Generic` selection) see `0L` as long.
            switch (itok->info.resolved) {
                case RT::Long:
                case RT::UnsignedLong:
                    il->isLong = true;
                    break;
                case RT::LongLong:
                case RT::UnsignedLongLong:
                    il->isLongLong = true;
                    break;
                default:
                    break;
            }
        } else {
            try { il->value = std::stoll(il->raw, nullptr, 0); } catch (...) { il->value = 0; }
        }
        il->kind = Expr::Kind::Integer;
        return il;
    }
    if (t->kind() == TokenKind::CharacterConstant) {
        auto tok = *lex.next();
        auto cl = make_ast<CharLiteral>();
        cl->span = tok.span;
        // Extract the decoded numeric value out of the CharacterToken variant.
        if (auto* ct = std::get_if<CharacterToken>(&tok.v)) {
            // #292: the lexer's value is already the int value of an unprefixed
            // constant: a single byte as (int)(char), several bytes packed
            // (docs/spec.md).
            cl->value = static_cast<std::int32_t>(ct->info.value);
            // #168: a prefixed constant keeps its whole code unit and its type.
            using RT = CharacterInfo::ResolvedType;
            switch (ct->info.resolved) {
            case RT::WChar:  cl->prefix = 'L'; break;
            case RT::Char16: cl->prefix = 'u'; break;
            case RT::Char32: cl->prefix = 'U'; break;
            default: break;
            }
            if (cl->prefix) cl->wvalue = ct->info.value;
        }
        cl->kind = Expr::Kind::Char;
        return cl;
    }
    if (t->kind() == TokenKind::FloatingConstant) {
        auto tok = *lex.next();
        auto fl = make_ast<FloatLiteral>();
        fl->span = tok.span;
        fl->raw = tok.lexeme();
        // 6.4.8p4: a pp-number that does not convert to a valid floating
        // constant (e.g. 0x1.2.3p4q) must be diagnosed, not truncated by
        // strtod's prefix parse.
        if (auto* ft = std::get_if<FloatingToken>(&tok.v); ft && ft->malformed) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "invalid floating constant '" + fl->raw + "'"; d.span = tok.span;
            diagnostics.push_back(std::move(d));
        }
        // Detect suffix (f/F/l/L). Strip before parsing.
        bool isFloat = false;
        std::string body = fl->raw;
        if (!body.empty()) {
            char last = body.back();
            if (last == 'f' || last == 'F') { isFloat = true; body.pop_back(); }
            else if (last == 'l' || last == 'L') { body.pop_back(); }
        }
        // Use strtod, not std::stod: a subnormal literal (e.g. DBL_TRUE_MIN,
        // 4.94e-324) underflows to ERANGE, which std::stod reports by *throwing*
        // out_of_range — the old catch then silently produced 0.0. strtod returns
        // the correctly-rounded (subnormal) value and merely sets errno.
        // #292: a float constant is converted straight to float with strtof;
        // strtod then a cast to float rounds twice and misses the nearest
        // float for a value just above the midpoint of two (6.4.4.2p3).
        fl->value = isFloat ? static_cast<double>(std::strtof(body.c_str(), nullptr))
                            : std::strtod(body.c_str(), nullptr);
        fl->isFloat = isFloat;
        fl->kind = Expr::Kind::Float;
        return fl;
    }
    // __builtin_offsetof(type-name, member): the byte offset of `member` within
    // the type, a size_t integer constant (C 7.19). Computed here at parse time
    // so it is a true integer constant expression — usable in _Static_assert /
    // case labels / array bounds — unlike the `&((T*)0)->m` fallback, which is
    // not an ICE (6.6p6). stddef.h's `offsetof` expands to this.
    if (t->kind() == TokenKind::Identifier && t->lexeme() == "__builtin_offsetof") {
        lex.next(); // consume __builtin_offsetof
        SourceSpan ofSpan = t->span;
        if (!acceptPunct("(")) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "expected '(' after __builtin_offsetof"; d.span = ofSpan;
            diagnostics.push_back(std::move(d));
            return nullptr;
        }
        auto specs = parseDeclarationSpecifiers();
        int ptrDepth = parseAbstractPointerDepth();
        std::vector<ExprPtr> dims; parseAbstractArrayDims(dims);
        diagnoseVMTypeName(dims, nullptr);
        auto structType = buildTypeNameNode(specs, ptrDepth, dims);
        if (!acceptPunct(",")) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "expected ',' in __builtin_offsetof";
            if (lex.peek()) d.span = lex.peek()->span;
            diagnostics.push_back(std::move(d));
        }
        std::string member;
        if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) {
            member = lex.peek()->lexeme(); lex.next();
        } else {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "expected member name in __builtin_offsetof";
            if (lex.peek()) d.span = lex.peek()->span;
            diagnostics.push_back(std::move(d));
        }
        // Consume any trailing member-designator suffix (`.sub`, `[idx]`) and the
        // closing ')'. (Nested designators beyond the first member are not
        // modelled; the common single-member form is exact.)
        while (lex.peek() && !(lex.peek()->kind() == TokenKind::Punctuator
                               && lex.peek()->lexeme() == ")"))
            lex.next();
        expectClose(")");   // #217
        auto off = ConstExprEvaluator::structMemberOffset(structType, member);
        auto il = make_ast<IntegerLiteral>();
        il->kind = Expr::Kind::Integer;
        il->isUnsigned = true; // size_t
        il->value = off.value_or(0);
        il->raw = std::to_string(il->value);
        il->span = ofSpan;
        if (!off.has_value()) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
            d.message = "__builtin_offsetof of an incomplete type or unknown member";
            d.span = ofSpan;
            diagnostics.push_back(std::move(d));
        }
        return il;
    }
    if (t->kind() == TokenKind::Identifier) {
        auto tok = *lex.next();
        return identifierOrEnumConstant(tok);
    }
    if (t->kind() == TokenKind::StringLiteral) {
        auto tok = *lex.next();
        auto sl = make_ast<StringLiteral>();
        sl->span = tok.span;
        sl->value = tok.lexeme();
        // #168: element type from the prefix (u8 elements are char).
        if (auto* st = std::get_if<StringLiteralToken>(&tok.v)) {
            if (st->prefix == "u") { sl->prefix = 'u'; sl->elemSize = 2; }
            else if (st->prefix == "U") { sl->prefix = 'U'; sl->elemSize = 4; }
            else if (st->prefix == "L") { sl->prefix = 'L'; sl->elemSize = 4; }
        }
        sl->kind = Expr::Kind::String;
        return sl;
    }
    // Generic selection: _Generic ( assignment-expression , generic-assoc-list )
    if (t->kind() == TokenKind::Keyword && t->lexeme() == "_Generic") {
        lex.next();
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected '(' after _Generic"; if (lex.peek()) d.span = lex.peek()->span; diagnostics.push_back(std::move(d));
            return nullptr;
        }
        // consume '('
        lex.next();
        // parse controlling assignment-expression
        ExprPtr ctrl = parseAssignmentExpression();
        if (!ctrl) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected controlling expression in _Generic"; if (lex.peek()) d.span = lex.peek()->span; diagnostics.push_back(std::move(d));
        }
        // expect comma
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",")) {
            if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ',' after controlling expression in _Generic"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
        } else lex.next();

        std::vector<GenericAssociation> assocs;
        bool defaultSeen = false;
        // parse generic-assoc-list: one or more generic-association separated by ','
        while (true) {
            if (!(lex.peek())) break;
            // check for default : assignment-expression
            if (lex.peek()->kind() == TokenKind::Keyword && lex.peek()->lexeme() == "default") {
                lex.next();
                if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":")) {
                    if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ':' after default in _Generic"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
                } else lex.next();
                ExprPtr ae = parseAssignmentExpression();
                GenericAssociation ga; ga.isDefault = true; ga.type = nullptr; ga.expr = ae;
                if (defaultSeen) {
                    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "duplicate default generic association in _Generic"; if (lex.peek()) d.span = lex.peek()->span; diagnostics.push_back(std::move(d));
                }
                defaultSeen = true;
                assocs.push_back(std::move(ga));
            } else {
                // attempt to parse type-name using declaration specifiers heuristic
                bool isTypeNameStart = false;
                if (lex.peek()) {
                    auto u = lex.peek();
                    if (u->kind() == TokenKind::Keyword) {
                        // #320: a specifier-qualifier-list may start with a
                        // type qualifier (`const int: …`, 6.7.7p1).
                        static const std::unordered_set<std::string> types = {"void","char","short","int","long","float","double","signed","unsigned","_Bool","_Complex","_Imaginary","struct","union","enum","const","volatile","restrict","_Atomic"};
                        if (types.count(u->lexeme())) isTypeNameStart = true;
                    } else if (u->kind() == TokenKind::Identifier) {
                        if (typedef_names.count(u->lexeme())) isTypeNameStart = true;
                    }
                }
                if (!isTypeNameStart) {
                    // error: expected type-name or default
                    wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected type name or 'default' in _Generic association"; if (lex.peek()) d.span = lex.peek()->span; diagnostics.push_back(std::move(d));
                    // try to recover by consuming token
                    lex.next();
                } else {
                    const auto assocStart = lex.peek()->span;   // #295
                    auto specs = parseDeclarationSpecifiers();
                    // A _Generic association type-name may carry an abstract
                    // declarator (`int *: …`, `int[4]: …`); build the full type
                    // so pointer/array associations match their controlling type.
                    auto assocTypeName = std::make_shared<TypeNameDecl>();   // #263
                    assocTypeName->span = assocStart;   // #332
                    int ptrDepth = parseAbstractPointerDepth(&assocTypeName->leadingPointers);
                    // #263: a parenthesized abstract declarator, `int (*)(int)`,
                    // parsed as sizeof's is. `tn` below folds it into one
                    // pointer; Semantic replaces that with the type it names
                    // (typeOfExpr, GenericSelection).
                    DeclaratorPtr absDecl;
                    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
                        absDecl = parseDeclarator();
                        if (declaratorContainsPointer(absDecl) && ptrDepth == 0) ptrDepth = 1;
                    }
                    std::vector<ExprPtr> arrayDims;
                    std::vector<SourceSpan> starDims;   // #296: `[*]` keeps this message
                    parseAbstractArrayDims(arrayDims, &starDims);
                    // #295: 6.5.1.1p2, an association's type shall not be
                    // variably modified; reported at the type name.
                    bool vmDim = !starDims.empty();
                    for (const auto &dim : arrayDims)
                        if (dim && !ConstExprEvaluator::isIntegerConstantExpr(dim)) vmDim = true;
                    auto vmLayer = ConstExprEvaluator::findVariablyModifiedLayer(absDecl);
                    if (vmDim || (vmLayer && !vmLayer->inParam)) {
                        wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
                        d.message = "'_Generic' association has a variably modified type (C17 6.5.1.1p2)";
                        d.span = assocStart;
                        diagnostics.push_back(std::move(d));
                    } else {
                        diagnoseVMTypeName(arrayDims, absDecl);
                    }
                    assocTypeName->specs = specs;
                    assocTypeName->absDecl = absDecl;
                    auto tn = buildTypeNameNode(specs, ptrDepth, arrayDims);
                    if (!tn) { tn = make_ast<TypeNode>(); tn->kind = TypeNode::Kind::Builtin; tn->text = "type"; }
                    // expect ':'
                    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":")) {
                        if (lex.peek()) { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ':' after type name in _Generic association"; d.span = lex.peek()->span; diagnostics.push_back(std::move(d)); }
                    } else lex.next();
                    ExprPtr ae = parseAssignmentExpression();
                    GenericAssociation ga; ga.isDefault = false; ga.type = tn; ga.expr = ae;
                    ga.typeName = assocTypeName;   // #263
                    ga.typeSpan = assocStart;      // #295
                    assocs.push_back(std::move(ga));
                }
            }

            // if next is ',' consume and continue; if ')' break; else try to continue
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
                lex.next();
                // allow trailing comma before ')'
                if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")") break;
                continue;
            }
            break;
        }

        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")") {
            lex.next();
        } else {
            { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' to close _Generic"; d.span = spanHere(); diagnostics.push_back(std::move(d)); }   // #217
        }

        auto ge = make_ast<GenericSelectionExpr>();
        ge->controlling = ctrl;
        ge->assocs = std::move(assocs);
        ge->kind = Expr::Kind::GenericSelection;
        ge->span = ctrl ? ctrl->span : SourceSpan{};
        return ge;
    }
    // parenthesized expressions and compound-literals
    if (t->kind() == TokenKind::Punctuator && t->lexeme() == "(") {
        const SourceSpan lparen = t->span;   // #219
        // consume '('
        lex.next();
        // heuristics: if it looks like a type-name, parse a possible compound-literal
        if (startsParenTypeName()) {
            // #261: the type name, its `)` and the compound literal are parsed as
            // the cast path does (abstract declarators, qualifier-first type
            // names); only the missing-`)` text is this path's own.
            ParenTypeName ptn;
            if (ExprPtr clit = parseParenTypeName(lparen, "expected ')' after type name", ptn)) return clit;
            // otherwise treat as parenthesized expression: parse assignment-expression
            return closeParenthesized(parseAssignmentExpression(), lparen);
        }

        // not a type-name: parse a parenthesized expression. A primary
        // `( expression )` admits a full (comma) expression, so use
        // parseExpression — otherwise `(1, 2)` would silently drop the comma
        // operand and the trailing tokens.
        return closeParenthesized(parseExpression(), lparen);
    }

    // No valid primary here. Return nullptr so callers (parseExpression,
    // parseAssignmentExpression, etc.) can report "no expression" — letting
    // `return;` correctly produce a value-less return, for instance.
    // Statement-terminator punctuators in particular must NEVER be consumed
    // by the expression parser.
    if (auto tok = lex.peek()) {
        if (tok->kind() == TokenKind::Punctuator) {
            const auto& lx = tok->lexeme();
            if (lx == ";" || lx == ")" || lx == "}" || lx == "]" || lx == ",") {
                return nullptr;
            }
        }
    }
    // A stray character that forms no valid token (6.4p1) is a hard error, not
    // something to recover from with a synthetic identifier. Diagnose it,
    // consume it so the parser makes progress, and report "no expression".
    if (auto tok = lex.peek(); tok && tok->kind() == TokenKind::Other) {
        wvmcc::Diagnostic d;
        d.severity = wvmcc::Diagnostic::Severity::Error;
        d.message = "stray '" + tok->lexeme() + "' in program";
        d.span = tok->span;
        diagnostics.push_back(std::move(d));
        lex.next();
        return nullptr;
    }
    // Last-resort fallback for genuinely unrecognized tokens — produce a
    // synthetic identifier so the rest of the parser can recover. Skipping
    // this would drop user code from the AST silently.
    auto next = lex.next();
    if (!next) return nullptr;  // nothing left to consume — avoid UB on empty optional
    auto tok = *next;
    auto id = make_ast<IdentifierExpr>();
    id->span = tok.span;
    id->name = tok.lexeme();
    id->kind = Expr::Kind::Ident;
    return id;
}

// Parse assignment-expression (right-associative for assignment operators)
ExprPtr Parser::parseAssignmentExpression() {
    // parse conditional-expression first (to support ternary operator as lhs)
    ExprPtr lhs = parseConditionalExpression();
    if (!lhs) return nullptr;

    // check for assignment operators
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        std::string op = lex.peek()->lexeme();
        // multi-char operators: check two-char forms first
        if (op == "=" || op == "*=" || op == "/=" || op == "%=" || op == "+=" || op == "-=" || op == "<<=" || op == ">>=" || op == "&=" || op == "^=" || op == "|=") {
            // consume operator
            const SourceSpan opSpan = lex.next()->span;   // #259
            // parse right-hand side as assignment-expression (right-associative)
            ExprPtr rhs = parseAssignmentExpression();
            auto be = make_ast<BinaryExpr>();
            be->opSpan = opSpan;
            be->op = op;
            be->lhs = lhs;
            be->rhs = rhs;
            be->kind = Expr::Kind::Binary;
            // set span from lhs to rhs if available
            be->span = lhs->span;
            if (rhs) be->span.end = rhs->span.end;
            return be;
        }
    }
    return lhs;
}

// expression: assignment-expression (',' assignment-expression)*
ExprPtr Parser::parseExpression() {
    ExprPtr lhs = parseAssignmentExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
        // consume comma
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseAssignmentExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = ",";
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// NOTE: `parseExpr()` was removed; use `parseAssignmentExpression()` or
// `parseConditionalExpression()` explicitly where needed.

// Parse unary expressions per C grammar (partial):
// Handles prefix ++/--, unary-operator cast-expression, sizeof, and _Alignof
ExprPtr Parser::parseUnaryExpression() {
    auto t = lex.peek();
    if (!t) return nullptr;

    // prefix ++ / --
    if (t->kind() == TokenKind::Punctuator) {
        std::string op = t->lexeme();
        if (op == "++" || op == "--") {
            lex.next();
            auto ue = make_ast<UnaryExpr>();
            ue->op = op;
            ue->rhs = parseUnaryExpression();
            ue->kind = Expr::Kind::Unary;
            // #212: from the operator to the end of the operand (6.5.3).
            ue->span = ue->rhs ? SourceSpan{t->span.begin, ue->rhs->span.end} : t->span;
            return ue;
        }
        // unary-operator cast-expression: & * + - ~ !
        if (op == "&" || op == "*" || op == "+" || op == "-" || op == "~" || op == "!") {
            lex.next();
            auto ue = make_ast<UnaryExpr>();
            ue->op = op;
            ue->rhs = parseCastExpression();
            ue->kind = Expr::Kind::Unary;
            // #212: from the operator to the end of the operand (6.5.3).
            ue->span = ue->rhs ? SourceSpan{t->span.begin, ue->rhs->span.end} : t->span;
            return ue;
        }
    }

    // keywords: sizeof, _Alignof
    if (t->kind() == TokenKind::Keyword) {
        std::string kw = t->lexeme();
        if (kw == "sizeof") {
            lex.next();
            // sizeof unary-expression or sizeof(type-name)
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
                // consume '('
                const SourceSpan sizeofLparen = lex.next()->span;
                // heuristic: next token starts a type-name?
                bool isType = false;
                if (lex.peek()) {
                    auto u = lex.peek();
                    if (u->kind() == TokenKind::Keyword) {
                        static const std::unordered_set<std::string> types = {"void","char","short","int","long","float","double","signed","unsigned","_Bool","_Complex","_Imaginary","struct","union","enum",
                            // A type-name may begin with a type-qualifier, e.g.
                            // `sizeof(const char *)`.
                            "const","volatile","restrict","_Atomic"};
                        if (types.count(u->lexeme())) isType = true;
                    } else if (u->kind() == TokenKind::Identifier) {
                        if (typedef_names.count(u->lexeme())) isType = true;
                    }
                }
                if (isType) {
                    const std::optional<SourceSpan> sizeofTypeStart =
                        lex.peek() ? std::optional<SourceSpan>(lex.peek()->span) : std::nullopt;   // #332
                    auto specs = parseDeclarationSpecifiers();
                    auto sizeofTypeName = std::make_shared<TypeNameDecl>();   // #254
                    sizeofTypeName->span = sizeofTypeStart;   // #332
                    int ptrDepth = parseAbstractPointerDepth(&sizeofTypeName->leadingPointers);
                    // Parenthesized abstract declarator, e.g. the `(*)(void)` of
                    // `sizeof(int (*)(void))` (a function pointer) — its size is a
                    // pointer's, so fold a pointer-bearing inner declarator into
                    // the pointer depth (mirrors the cast path). #282: that fold
                    // is the type only when `full` below is null (a function
                    // layer, #263).
                    DeclaratorPtr absDecl;
                    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
                        absDecl = parseDeclarator();
                        if (declaratorContainsPointer(absDecl) && ptrDepth == 0) ptrDepth = 1;
                    }
                    std::vector<ExprPtr> arrayDims;
                    parseAbstractArrayDims(arrayDims);
                    sizeofTypeName->arrayDims = arrayDims;   // #324
                    // #282: the full type through the parenthesized declarator, as
                    // parseParenTypeName gives it (#269), so that
                    // `sizeof(int (*[2])[3])` is an array of pointers, not `int *`.
                    // An array type is kept too, unlike a cast's.
                    sizeofTypeName->absDecl = absDecl;
                    TypeNodePtr full = absDecl ? applyAbstractDeclarator(buildTypeNameNode(specs, 0), *sizeofTypeName, arrayDims) : nullptr;
                    // #234: `sizeof (T){ ... }` is sizeof of a compound literal,
                    // a postfix-expression (6.5.2.5p1, 6.5.3). Look past the `)`:
                    // if `{` follows, the literal is parsed as in
                    // parseParenTypeName (its own VLA and variably-modified
                    // checks, its postfix suffixes) and is the operand, as in
                    // `sizeof ((T){ ... })`. Otherwise the `)` is given back and
                    // the type name is handled as before.
                    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")") {
                        const Token rparen = *lex.next();
                        if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
                            sizeofTypeName->specs = specs;
                            sizeofTypeName->absDecl = absDecl;
                            ParenTypeName ptn;
                            ptn.specs = specs;
                            ptn.pointerDepth = ptrDepth;
                            ptn.typeName = sizeofTypeName;
                            ptn.absDecl = absDecl;
                            ptn.arrayDims = arrayDims;
                            ptn.type = full;
                            // #289: a function layer, as in parseParenTypeName.
                            if (!ptn.type && absDecl) ptn.type = sizeofAbstractDeclaratorType(buildTypeNameNode(specs, 0), *sizeofTypeName, arrayDims);
                            auto se = make_ast<SizeofExpr>();
                            se->type = std::nullopt;
                            se->expr = parseCompoundLiteralAfterTypeName(sizeofLparen, ptn);
                            se->kind = Expr::Kind::Sizeof;
                            se->span = t->span;
                            return se;
                        }
                        lex.pushBack(rparen);
                    }
                    // #293: a block-scope `sizeof(T[n])` is evaluated at run time;
                    // #295: any block-scope VM type name is accepted.
                    diagnoseBlockScopeVMTypeName(arrayDims, absDecl);
                    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                        { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after type name in sizeof"; d.span = spanHere(); diagnostics.push_back(std::move(d)); }   // #217: also at end of input
                    } else lex.next();
                    auto se = make_ast<SizeofExpr>();
                    sizeofTypeName->specs = specs;
                    sizeofTypeName->absDecl = absDecl;
                    se->typeName = sizeofTypeName;
                    if (ptrDepth > 0 || !arrayDims.empty()) {
                        // Abstract pointer/array declarator (`sizeof(T *)`,
                        // `sizeof(T[N])`): resolve the full type here rather than
                        // through the typeSpecs path (which has no declarator).
                        // #285: with a function layer applyAbstractDeclarator
                        // gives null; sizeofAbstractDeclaratorType keeps it.
                        if (!full && absDecl) full = sizeofAbstractDeclaratorType(buildTypeNameNode(specs, 0), *sizeofTypeName, arrayDims);
                        se->type = full ? full : buildTypeNameNode(specs, ptrDepth, arrayDims);
                    } else {
                        se->typeSpecs = specs; // codegen resolves via canonicalTypeRepr
                    }
                    se->expr = nullptr;
                    se->kind = Expr::Kind::Sizeof;
                    se->span = t->span;
                    return se;
                } else {
                    // Not a type-name, so this `(` opens a parenthesized
                    // expression and the operand is the unary-expression it
                    // begins. `( expression )` admits the comma operator, and
                    // as a primary-expression it takes trailing postfix
                    // operators: `sizeof (*p)[0]` is sizeof of an element, not
                    // of `*p` (6.5.3p1, 6.5.2). Mirror the cast path: the paren
                    // is already consumed here, so apply the suffixes ourselves
                    // or the `[0]` is left behind as a stray token.
                    ExprPtr inner = closeParenthesized(parseExpression(), sizeofLparen);
                    inner = applyPostfixSuffix(inner);
                    auto se = make_ast<SizeofExpr>();
                    se->type = std::nullopt;
                    se->expr = inner;
                    se->kind = Expr::Kind::Sizeof;
                    se->span = t->span;
                    return se;
                }
            }
            // sizeof unary-expression
            auto se = make_ast<SizeofExpr>();
            se->type = std::nullopt;
            se->expr = parseUnaryExpression();
            se->kind = Expr::Kind::Sizeof;
            se->span = t->span;
            return se;
        }

        if (kw == "_Alignof") {
            lex.next();
            // #258: C17 allows only `_Alignof ( type-name )` (6.5.3p1). An
            // expression operand, with or without parentheses, is reported at
            // the `_Alignof` keyword, as host cc does with -pedantic-errors.
            // The operand is still parsed so recovery continues after it.
            auto reportAlignofExpression = [&]() {
                wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "'_Alignof' applied to an expression is not allowed in ISO C17; use a parenthesized type name";
                d.span = t->span; diagnostics.push_back(std::move(d));
            };
            if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(")) {
                reportAlignofExpression();
                auto ae = make_ast<AlignOfExpr>();
                ae->expr = parseUnaryExpression();
                ae->kind = Expr::Kind::AlignOf;
                ae->span = t->span;
                return ae;
            }
            lex.next();
            // `_Alignof ( type-name )` is the only standard form (6.5.3.4). Use
            // the sizeof type-vs-expression heuristic to tell the two apart.
            {
                bool isType = false;
                if (lex.peek()) {
                    auto u = lex.peek();
                    if (u->kind() == TokenKind::Keyword) {
                        static const std::unordered_set<std::string> tnames = {"void","char","short","int","long","float","double","signed","unsigned","_Bool","_Complex","_Imaginary","struct","union","enum","const","volatile","restrict","_Atomic"};
                        if (tnames.count(u->lexeme())) isType = true;
                    } else if (u->kind() == TokenKind::Identifier) {
                        if (typedef_names.count(u->lexeme())) isType = true;
                    }
                }
                if (!isType) {
                    reportAlignofExpression();
                    ExprPtr inner = parseAssignmentExpression();
                    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")") lex.next();
                    else { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after _Alignof expression"; d.span = spanHere(); diagnostics.push_back(std::move(d)); }   // #217
                    auto ae = make_ast<AlignOfExpr>();
                    ae->expr = inner;
                    ae->kind = Expr::Kind::AlignOf;
                    ae->span = t->span;
                    return ae;
                }
            }
            const std::optional<SourceSpan> aoTypeStart =
                lex.peek() ? std::optional<SourceSpan>(lex.peek()->span) : std::nullopt;   // #332
            auto specs = parseDeclarationSpecifiers();
            auto aoTypeName = std::make_shared<TypeNameDecl>();   // #263
            aoTypeName->span = aoTypeStart;   // #332
            int aoPtrDepth = parseAbstractPointerDepth(&aoTypeName->leadingPointers);
            // #263: a parenthesized abstract declarator, `int (*)(int)`, as in
            // sizeof: the full type when applyAbstractDeclarator gives one,
            // else (a function layer) the fold into one pointer, whose
            // alignment is the same.
            DeclaratorPtr aoAbsDecl;
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
                // #324 (G1): 6.7.7p2, a `(` followed by `)` or a type name
                // opens a parameter list: `int(void)` is a function type,
                // which Semantic reports (6.5.3.4p1).
                const Token lp = *lex.next();
                const bool paramList = (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator
                                        && (lex.peek()->lexeme() == ")" || lex.peek()->lexeme() == "..."))
                    || startsParenTypeName();
                lex.pushBack(lp);
                aoAbsDecl = parseDeclarator(paramList);
                if (declaratorContainsPointer(aoAbsDecl) && aoPtrDepth == 0) aoPtrDepth = 1;
            }
            std::vector<ExprPtr> aoArrayDims;
            parseAbstractArrayDims(aoArrayDims);
            // #293: at block scope `_Alignof(T[n])` is the element's alignment
            // (6.5.3.4p3); the operand is not evaluated (#295: any VM type).
            diagnoseBlockScopeVMTypeName(aoArrayDims, aoAbsDecl);
            aoTypeName->specs = specs;
            aoTypeName->absDecl = aoAbsDecl;
            TypeNodePtr aoFull = aoAbsDecl ? applyAbstractDeclarator(buildTypeNameNode(specs, 0), *aoTypeName, aoArrayDims) : nullptr;
            if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                { wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ')' after type name in _Alignof"; d.span = spanHere(); diagnostics.push_back(std::move(d)); }   // #217: also at end of input
            } else lex.next();
            auto ae = make_ast<AlignOfExpr>();
            ae->typeName = aoTypeName;   // #263
            if (aoPtrDepth > 0 || !aoArrayDims.empty()) {
                // Abstract pointer/array declarator.
                ae->type = aoFull ? aoFull : buildTypeNameNode(specs, aoPtrDepth, aoArrayDims);
            } else {
                ae->typeSpecs = specs; // codegen resolves via canonicalTypeRepr
                ae->type = make_ast<TypeNode>();
                ae->type->kind = TypeNode::Kind::Builtin; ae->type->text = "type";
            }
            // build a simple textual representation of the parsed type-specifiers
            auto makeTypeText = [&](const DeclarationSpecifiers &specs)->std::string {
                std::string out;
                for (const auto &ts : specs.typeSpecifiers) {
                    if (!out.empty()) out += " ";
                    switch (ts.kind) {
                        case DeclarationSpecifiers::TypeSpecifier::Kind::Simple: {
                            bool first = true;
                            for (auto st : ts.simple) {
                                if (!first) out += " ";
                                first = false;
                                using S = DeclarationSpecifiers::SimpleTypeSpecifier;
                                switch (st) {
                                    case S::Void: out += "void"; break;
                                    case S::Char: out += "char"; break;
                                    case S::Short: out += "short"; break;
                                    case S::Int: out += "int"; break;
                                    case S::Long: out += "long"; break;
                                    case S::Float: out += "float"; break;
                                    case S::Double: out += "double"; break;
                                    case S::Signed: out += "signed"; break;
                                    case S::Unsigned: out += "unsigned"; break;
                                    case S::Bool: out += "_Bool"; break;
                                    case S::Complex: out += "_Complex"; break;
                                    case S::Imaginary: out += "_Imaginary"; break;
                                    default: break;
                                }
                            }
                            break;
                        }
                        case DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion:
                            out += (ts.su && ts.su->kind == StructOrUnionSpecifier::Kind::Struct) ? "struct" : "union";
                            if (ts.su && ts.su->name) { out += " "; out += *ts.su->name; }
                            break;
                        case DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName:
                            out += ts.text; break;
                        case DeclarationSpecifiers::TypeSpecifier::Kind::Enum:
                            out += "enum"; if (ts.en && ts.en->name) { out += " "; out += *ts.en->name; } break;
                        case DeclarationSpecifiers::TypeSpecifier::Kind::Atomic:
                            out += "_Atomic"; break;
                        case DeclarationSpecifiers::TypeSpecifier::Kind::Other:
                            out += ts.text; break;
                    }
                }
                return out;
            };
            ae->typeText = makeTypeText(specs);
            ae->kind = Expr::Kind::AlignOf;
            ae->span = t->span;
            return ae;
        }
    }

    // fallback: postfix-expression
    return parsePostfixExpression();
}

// Parse postfix-expression including indexing, calls, member access, postfix ++/--
ExprPtr Parser::applyPostfixSuffix(ExprPtr lhs) {
    while (true) {
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator)) break;
        std::string p = lex.peek()->lexeme();

        if (p == "[") {
            const SourceSpan bracketSpan = lex.next()->span;   // #239
            ExprPtr idx = parseAssignmentExpression();
            expectClose("]");   // #217
            auto ie = make_ast<IndexExpr>();
            ie->base = lhs; ie->index = idx; ie->kind = Expr::Kind::Index; ie->span = lhs->span;
            ie->bracketSpan = bracketSpan;
            if (idx) ie->span.end = idx->span.end;
            lhs = ie; continue;
        }
        if (p == "(") {
            // Special-case __builtin_va_arg(expr, type-name): second arg is a
            // type-name, not an expression. Build a CallExpr with vaArgType
            // populated so codegen can size/load the slot correctly.
            bool isVaArg = false;
            if (lhs && lhs->kind == Expr::Kind::Ident) {
                const auto& id = static_cast<const IdentifierExpr&>(*lhs);
                if (id.name == "__builtin_va_arg") isVaArg = true;
            }
            if (isVaArg) {
                lex.next(); // '('
                std::vector<ExprPtr> args;
                ExprPtr apExpr = parseAssignmentExpression();
                args.push_back(apExpr);
                if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") {
                    lex.next();
                } else {
                    wvmcc::Diagnostic d;
                    d.severity = wvmcc::Diagnostic::Severity::Error;
                    d.message = "__builtin_va_arg expects (va_list, type-name)";
                    if (lex.peek()) d.span = lex.peek()->span;
                    diagnostics.push_back(std::move(d));
                }
                // Parse the type-name as declaration-specifiers + optional abstract declarator.
                auto vaSpecs = parseDeclarationSpecifiers();
                bool sawPointer = false;
                while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "*") {
                    lex.next();
                    sawPointer = true;
                    // skip qualifiers after '*'
                    while (lex.peek() && lex.peek()->kind() == TokenKind::Keyword) {
                        std::string qk = lex.peek()->lexeme();
                        if (qk == "const" || qk == "volatile" || qk == "restrict" || qk == "_Atomic") {
                            if (qk == "_Atomic") diagnoseUnsupportedTypeKeyword(*lex.peek());   // #175
                            lex.next();
                        } else break;
                    }
                }
                expectClose(")");   // #217
                // Build a TypeNode from the parsed specifiers.
                auto tn = make_ast<TypeNode>();
                if (!vaSpecs.typeSpecifiers.empty()
                    && vaSpecs.typeSpecifiers[0].kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) {
                    tn->kind = TypeNode::Kind::Builtin;
                    tn->simple = vaSpecs.typeSpecifiers[0].simple;
                } else {
                    tn->kind = TypeNode::Kind::Builtin;
                }
                if (sawPointer) {
                    auto ptr = make_ast<TypeNode>();
                    ptr->kind = TypeNode::Kind::Pointer;
                    ptr->pointee = tn;
                    tn = ptr;
                }
                auto ce = make_ast<CallExpr>();
                ce->callee = lhs;
                ce->args = std::move(args);
                ce->vaArgType = tn;
                ce->kind = Expr::Kind::Call;
                ce->span = lhs->span;
                lhs = ce;
                continue;
            }

            lex.next();
            std::vector<ExprPtr> args;
            if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
                while (true) {
                    ExprPtr a = parseAssignmentExpression();
                    args.push_back(a);
                    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ",") { lex.next(); continue; }
                    break;
                }
            }
            expectClose(")");   // #217
            auto ce = make_ast<CallExpr>();
            ce->callee = lhs; ce->args = std::move(args); ce->kind = Expr::Kind::Call; ce->span = lhs->span;
            lhs = ce; continue;
        }
        if (p == "." || p == "->") {
            bool isArrow = (p == "->"); lex.next();
            std::string member;
            SourceSpan memberSpan{};
            if (lex.peek() && lex.peek()->kind() == TokenKind::Identifier) { member = lex.peek()->lexeme(); memberSpan = lex.next()->span; }
            auto me = make_ast<MemberExpr>();
            me->base = lhs; me->member = member; me->isArrow = isArrow; me->kind = Expr::Kind::Member; me->span = lhs->span;
            me->memberSpan = memberSpan;   // #270
            lhs = me; continue;
        }
        if (p == "++" || p == "--") {
            const SourceSpan opSpan = lex.next()->span;   // #239
            auto pe = make_ast<PostfixUnaryExpr>();
            pe->op = (p == "++") ? PostfixUnaryExpr::Op::Inc : PostfixUnaryExpr::Op::Dec;
            pe->opSpan = opSpan;
            pe->base = lhs; pe->kind = Expr::Kind::PostfixUnary; pe->span = lhs->span;
            lhs = pe; continue;
        }
        break;
    }
    return lhs;
}

ExprPtr Parser::parsePostfixExpression() {
    // start with a primary expression
    ExprPtr lhs = parsePrimary();
    if (!lhs) return nullptr;
    return applyPostfixSuffix(lhs);
}


// Parse conditional-expression: logical-or or '?:' ternary form
ExprPtr Parser::parseConditionalExpression() {
    // Parse a conditional-expression per C 6.5.15:
    //   conditional-expression: logical-OR-expression
    //                         | logical-OR-expression ? expression : conditional-expression
    ExprPtr lhs = parseLogicalOrExpression();
    if (!lhs) return nullptr;

    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "?") {
        // consume '?'
        lex.next();
        // parse second operand (expression)
        ExprPtr thenExpr = parseAssignmentExpression();

        // expect ':'
        if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ":")) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "expected ':' in conditional expression"; if (lex.peek()) d.span = lex.peek()->span; diagnostics.push_back(std::move(d));
        } else {
            lex.next();
        }

        // parse third operand (conditional-expression) — right-associative
        ExprPtr elseExpr = parseConditionalExpression();

        auto te = make_ast<TernaryExpr>();
        te->cond = lhs;
        te->thenExpr = thenExpr;
        te->elseExpr = elseExpr;
        te->kind = Expr::Kind::Ternary;
        te->span = lhs->span;
        if (elseExpr) te->span.end = elseExpr->span.end;
        else if (thenExpr) te->span.end = thenExpr->span.end;

        // NOTE: Semantic type checks required by C 6.5.15 (scalar condition, operand compatibility)
        // cannot be fully performed in the parser without a type system. Defer to semantic phase.
        if (!thenExpr || !elseExpr) {
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = "incomplete conditional expression"; if (te->span.end.line==0) { if (lex.peek()) d.span = lex.peek()->span; } else d.span = te->span; diagnostics.push_back(std::move(d));
        }

        return te;
    }
    return lhs;
}

// logical-AND-expression: parse left-associative series of '&&' operations.
// For now operands are parsed with `parseAssignmentExpression()`; when the
// full expression grammar is available this should be adjusted to use the
// appropriate lower-precedence parsers (inclusive-or, etc.).
ExprPtr Parser::parseLogicalAndExpression() {
    ExprPtr lhs = parseInclusiveOrExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "&&") {
        // consume '&&'
        auto opTok = *lex.next();
        ExprPtr rhs = parseInclusiveOrExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opTok.span;   // #259
        be->op = "&&";
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// logical-OR-expression: parse left-associative series of '||' operations.
ExprPtr Parser::parseLogicalOrExpression() {
    ExprPtr lhs = parseLogicalAndExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "||") {
        // consume '||'
        auto opTok = *lex.next();
        ExprPtr rhs = parseLogicalAndExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opTok.span;   // #259
        be->op = "||";
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// exclusive-OR-expression: left-associative '^' using lower-level operands
ExprPtr Parser::parseExclusiveOrExpression() {
    ExprPtr lhs = parseAndExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "^") {
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseAndExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = "^";
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// inclusive-OR-expression: left-associative '|' using exclusive-or as operand
ExprPtr Parser::parseInclusiveOrExpression() {
    ExprPtr lhs = parseExclusiveOrExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "|") {
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseExclusiveOrExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = "|";
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// shift-expression: parse left-associative '<<' and '>>' using assignment-expression as base
// shift-expression: parse left-associative '<<' and '>>' using additive-expression as base
ExprPtr Parser::parseShiftExpression() {
    ExprPtr lhs = parseAdditiveExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        std::string op = lex.peek()->lexeme();
        if (op != "<<" && op != ">>") break;
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseAdditiveExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = op;
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// multiplicative-expression: '*', '/', '%' (left-associative)
ExprPtr Parser::parseMultiplicativeExpression() {
    ExprPtr lhs = parseCastExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        std::string op = lex.peek()->lexeme();
        if (op != "*" && op != "/" && op != "%") break;
        const SourceSpan opSpan = lex.next()->span;   // #259
        // multiplicative-expression: ... ('*'|'/'|'%') cast-expression.
        // The RHS is a cast-expression, not merely a unary-expression, so a
        // cast such as `x / (int)y` binds the cast to the divisor instead of
        // mis-parsing the trailing tokens.
        ExprPtr rhs = parseCastExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = op;
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// cast-expression: unary-expression | ( type-name ) cast-expression
// True if any layer of the (possibly abstract) declarator chain is a pointer,
// e.g. `(*)(int)` (pointer to function) or `(*)[3]` (pointer to array).
static bool declaratorContainsPointer(const DeclaratorPtr &d) {
    for (auto cur = d; cur; cur = (cur->inner.has_value() ? *cur->inner : nullptr)) {
        if (cur->kind == Declarator::Kind::Pointer) return true;
    }
    return false;
}

// #261: does the token after a `(` start a type name? The check the cast path
// used, shared with parsePrimary's `(` (the operand of prefix ++/--).
bool Parser::startsParenTypeName() {
    bool isTypeNameStart = false;
    if (lex.peek()) {
        auto t = lex.peek();
        if (t->kind() == TokenKind::Keyword) {
            static const std::unordered_set<std::string> types = {
                "void","char","short","int","long","float","double","signed","unsigned",
                "_Bool","_Complex","_Imaginary","struct","union","enum",
                // Type qualifiers can lead a type-name in a cast:
                //   (const unsigned char *)p
                "const","volatile","restrict","_Atomic"
            };
            if (types.count(t->lexeme())) isTypeNameStart = true;
        } else if (t->kind() == TokenKind::Identifier) {
            if (typedef_names.count(t->lexeme())) isTypeNameStart = true;
        }
    }
    return isTypeNameStart;
}

// #261: parse a type name after its `(` (already consumed, at `lparen`) and the
// closing `)`, reporting `missingParen` when it is absent, into `out`. If a `{`
// follows, parse the compound literal with its postfix suffixes and return it;
// otherwise return null and leave the next token in place. Moved from the cast
// path unchanged, except that the diagnostic text is the caller's.
ExprPtr Parser::parseParenTypeName(const SourceSpan &lparen, const char *missingParen, ParenTypeName &out) {
    const std::optional<SourceSpan> typeStart =
        lex.peek() ? std::optional<SourceSpan>(lex.peek()->span) : std::nullopt;   // #332
    out.specs = parseDeclarationSpecifiers();
    const auto &specs = out.specs;
    // Minimal abstract-declarator support: count leading `*`s so we
    // can recognise pointer casts like `(unsigned char *)p`. We don't
    // attempt array/function abstract declarators yet — they aren't
    // needed by libc's cast usage and only show up in odd corners.
    int &castPointerDepth = out.pointerDepth;
    out.typeName = std::make_shared<TypeNameDecl>();   // #254
    out.typeName->span = typeStart;   // #332
    auto &castTypeName = out.typeName;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator
           && lex.peek()->lexeme() == "*") {
        const SourceSpan star = lex.next()->span;
        castPointerDepth++;
        TypeQualifier q = TypeQualifier::None;
        // Skip any qualifier tokens (const/volatile/restrict) after `*`.
        while (lex.peek() && lex.peek()->kind() == TokenKind::Keyword) {
            const auto &kw = lex.peek()->lexeme();
            if (kw == "const") q |= TypeQualifier::Const;
            else if (kw == "volatile") q |= TypeQualifier::Volatile;
            else if (kw == "restrict") q |= TypeQualifier::Restrict;
            else break;
            lex.next();
        }
        castTypeName->leadingPointers.emplace_back(q, star);
    }
    // A parenthesized abstract declarator such as `(*)(int)` (a pointer
    // to function) or `(*)[3]` (a pointer to array): parse it with the
    // declarator parser and, since the cast target is then a pointer
    // (i64), fold it into the pointer depth.
    DeclaratorPtr &castAbsDecl = out.absDecl;
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
        castAbsDecl = parseDeclarator();
        if (declaratorContainsPointer(castAbsDecl) && castPointerDepth == 0) castPointerDepth = 1;
    }
    castTypeName->specs = specs;
    castTypeName->absDecl = castAbsDecl;
    // Abstract array declarator suffix, e.g. the `[]` / `[3]` of a
    // compound literal `(int[]){…}` or `(int[3]){…}`. Without consuming
    // it here the `[` trips the ')' check below.
    std::vector<ExprPtr> &castArrayDims = out.arrayDims;
    parseAbstractArrayDims(castArrayDims);
    castTypeName->arrayDims = castArrayDims;   // #324
    // #269: the full type through the parenthesized declarator, so that
    // `(int (*)[2])` is a pointer to an array, not the `int *` that the
    // pointer depth above gives.
    if (castAbsDecl) out.type = applyAbstractDeclarator(buildTypeNameNode(specs, 0), *castTypeName, castArrayDims);
    // #289: with a function layer applyAbstractDeclarator gives null; keep it
    // through sizeofAbstractDeclaratorType, so that a compound literal
    // `(int (*[2])(int)){…}` is an array of function pointers, not `int *`.
    // Only the compound literal uses out.type (the cast path builds its own).
    if (castAbsDecl && !out.type) out.type = sizeofAbstractDeclaratorType(buildTypeNameNode(specs, 0), *castTypeName, castArrayDims);
    if (!(lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == ")")) {
        {   // #217: also at end of input
            wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error; d.message = missingParen; d.span = spanHere(); diagnostics.push_back(std::move(d));
        }
    } else {
        lex.next();
    }
    return parseCompoundLiteralAfterTypeName(lparen, out);
}

// #234: the compound literal after a parenthesized type name `ptn` whose `)`
// has been consumed, with its postfix suffixes, or null (nothing consumed) if
// no `{` follows. Moved from parseParenTypeName unchanged, so that the sizeof
// type-name path, which parses its own type name, shares it.
ExprPtr Parser::parseCompoundLiteralAfterTypeName(const SourceSpan &lparen, const ParenTypeName &ptn) {
    const auto &specs = ptn.specs;
    const int castPointerDepth = ptn.pointerDepth;
    const auto &castTypeName = ptn.typeName;
    const DeclaratorPtr &castAbsDecl = ptn.absDecl;
    const std::vector<ExprPtr> &castArrayDims = ptn.arrayDims;
    // If a '{' follows the type-name, this is a compound-literal: (type-name) { initializer-list }
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
        auto clit = make_ast<CompoundLiteral>();
        clit->lparenSpan = lparen;   // #259
        // Constraint (6.5.2.5p1): the type-name of a compound literal
        // shall not be a variable length array — i.e. any specified
        // array dimension must be an integer constant expression. An
        // unsized `[]` (null dim) is allowed (completed by the list).
        // Build the full type-name, carrying any pointer/array adornment
        // (`(int[]){…}` must be an array type, not a bare `int`).
        auto tn = ptn.type ? ptn.type : buildTypeNameNode(specs, castPointerDepth, castArrayDims);
        if (!tn) { tn = make_ast<TypeNode>(); tn->kind = TypeNode::Kind::Builtin; tn->text = "type"; }
        // #295: the literal's own type decides, so that a pointer to a VLA,
        // `(int (*)[n]){…}`, is accepted at block scope (it is variably
        // modified, not a VLA type); its bounds are inside the pointer.
        if (ConstExprEvaluator::isVlaType(tn)) {
            for (auto t = tn; t && t->kind == TypeNode::Kind::Array; t = t->element) {
                if (!ConstExprEvaluator::hasVariableBound(t)) continue;
                wvmcc::Diagnostic d; d.severity = wvmcc::Diagnostic::Severity::Error;
                d.message = "variable length array type is not permitted in a compound literal";
                d.span = (*t->sizeExpr)->span;
                diagnostics.push_back(std::move(d));
                break;
            }
        } else {
            diagnoseBlockScopeVMTypeName({}, castAbsDecl);
        }
        clit->type = tn;
        clit->typeName = castTypeName;   // #254
        // parse initializer-list using existing helper
        clit->init = parseInitializer();
        clit->kind = Expr::Kind::CompoundLiteral;
        // #240: from the `(` of the type name, as host cc ranges it.
        clit->span = clit->init ? SourceSpan{lparen.begin, clit->init->span.end} : SourceSpan{};
        // A compound literal is a postfix-expression: it may be followed
        // by `[i]`, `.m`, `->m`, `++`/`--`, etc. — e.g. `(int[]){…}[1]`.
        return applyPostfixSuffix(clit);
    }
    return nullptr;
}

ExprPtr Parser::parseCastExpression() {
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "(") {
        // consume '('; #212: a cast's span starts here
        const SourceSpan lparenSpan = lex.next()->span;
        if (startsParenTypeName()) {
            // #261: the type name, its `)` and a compound literal are parsed by
            // parseParenTypeName, which parsePrimary's `(` shares.
            ParenTypeName ptn;
            if (ExprPtr clit = parseParenTypeName(lparenSpan, "expected ')' after type name in cast", ptn)) return clit;
            const auto &specs = ptn.specs;
            const int castPointerDepth = ptn.pointerDepth;
            const auto &castTypeName = ptn.typeName;

            diagnoseBlockScopeVMTypeName(ptn.arrayDims, ptn.absDecl);   // #295
            ExprPtr rhs = parseCastExpression();
            auto ce = make_ast<CastExpr>();
            ce->expr = rhs;
            ce->kind = Expr::Kind::Cast;
            // build a minimal TypeNode from specs
            auto tn = make_ast<TypeNode>();
            if (!specs.typeSpecifiers.empty()) {
                // try to stringify first specifier
                auto &ts = specs.typeSpecifiers.front();
                if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple) { tn->kind = TypeNode::Kind::Builtin; tn->simple = ts.simple; }
                else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::StructOrUnion && ts.su) { tn->kind = (ts.su->kind == StructOrUnionSpecifier::Kind::Struct) ? TypeNode::Kind::Struct : TypeNode::Kind::Union; tn->su = ts.su; }
                else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Enum) { tn->kind = TypeNode::Kind::Enum; }
                else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Other) { tn->kind = TypeNode::Kind::Builtin; tn->text = ts.text; }
                // #253: keep a typedef-name; Semantic resolves it (resolveTypeNameTypedefs).
                else if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::TypedefName) { tn->kind = TypeNode::Kind::Builtin; tn->text = ts.text; }
                else { tn->kind = TypeNode::Kind::Builtin; tn->text = "type"; }
                // #320 A20: the base type's qualifiers, as buildTypeNameNode
                // records them, so `(const int *)c` points to const int.
                tn->qual = specs.typeQualFlags | ts.typedefQual;
                if (ts.kind == DeclarationSpecifiers::TypeSpecifier::Kind::Simple)
                    tn->memspace = ts.typedefMemspace;   // #336
            } else { tn->kind = TypeNode::Kind::Builtin; tn->text = "type"; }
            // #269: a parenthesized abstract declarator names the full type,
            // `(int (*)[2])v` a pointer to an array, when it is a pointer (a
            // cast to an array type, 6.5.4p2, keeps the old type); on the
            // cast's own base, so the specifier mapping above is unchanged.
            TypeNodePtr full = ptn.absDecl ? applyAbstractDeclarator(tn, *castTypeName, ptn.arrayDims) : nullptr;
            // #320 A22: a cast to an array type keeps that type, so Semantic
            // can report it (6.5.4p2).
            if (full && (full->kind == TypeNode::Kind::Pointer || full->kind == TypeNode::Kind::Array)) tn = full;
            // Wrap in Pointer layers for each `*` in the abstract declarator.
            else {
            for (int i = 0; i < castPointerDepth; ++i) {
                auto wrap = make_ast<TypeNode>();
                wrap->kind = TypeNode::Kind::Pointer;
                wrap->pointee = tn;
                tn = wrap;
            }
            for (auto it = ptn.arrayDims.rbegin(); it != ptn.arrayDims.rend(); ++it) {   // #320 A22
                auto a = make_ast<TypeNode>();
                a->kind = TypeNode::Kind::Array;
                a->element = tn;
                if (*it) a->sizeExpr = *it;
                tn = a;
            }
            }
            ce->type = tn;
            ce->typeName = castTypeName;   // #254
            // #212: from the `(` to the end of the operand (6.5.4).
            ce->span = ce->expr ? SourceSpan{lparenSpan.begin, ce->expr->span.end} : SourceSpan{};
            return ce;
        }

        // not a type-name: treat as a parenthesized expression. `( expression )`
        // admits a full (comma) expression, so use parseExpression — otherwise
        // `(1, 2)` silently drops the comma operand and leaves trailing tokens.
        ExprPtr inner = closeParenthesized(parseExpression(), lparenSpan);
        // A parenthesized expression is a primary-expression, so trailing
        // postfix operators apply to it: `(p)->m`, `(p)[i]`, `(e).m`, `(f)(x)`,
        // `(x)++`. Because this paren is consumed here (in the cast parser, which
        // intercepts `(` before parsePostfixExpression), apply the postfix suffix
        // ourselves — otherwise the trailing `->`/`[]`/… would be dropped.
        return applyPostfixSuffix(inner);
    }
    // otherwise unary-expression
    return parseUnaryExpression();
}

// additive-expression: '+' and '-' (left-associative) using multiplicative-expression as operand
ExprPtr Parser::parseAdditiveExpression() {
    ExprPtr lhs = parseMultiplicativeExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        std::string op = lex.peek()->lexeme();
        if (op != "+" && op != "-") break;
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseMultiplicativeExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = op;
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// relational-expression: < > <= >= using shift-expression as operand
ExprPtr Parser::parseRelationalExpression() {
    ExprPtr lhs = parseShiftExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        std::string op = lex.peek()->lexeme();
        if (op != "<" && op != ">" && op != "<=" && op != ">=") break;
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseShiftExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = op;
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// equality-expression: == != using relational-expression as operand
ExprPtr Parser::parseEqualityExpression() {
    ExprPtr lhs = parseRelationalExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator) {
        std::string op = lex.peek()->lexeme();
        if (op != "==" && op != "!=") break;
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseRelationalExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = op;
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

// AND-expression: bitwise '&' using equality-expression as operand
ExprPtr Parser::parseAndExpression() {
    ExprPtr lhs = parseEqualityExpression();
    if (!lhs) return nullptr;
    while (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "&") {
        const SourceSpan opSpan = lex.next()->span;   // #259
        ExprPtr rhs = parseEqualityExpression();
        auto be = make_ast<BinaryExpr>();
        be->opSpan = opSpan;
        be->op = "&";
        be->lhs = lhs;
        be->rhs = rhs;
        be->kind = Expr::Kind::Binary;
        be->span = lhs->span;
        if (rhs) be->span.end = rhs->span.end;
        lhs = be;
    }
    return lhs;
}

InitializerPtr Parser::parseInitializer() {
    // If next token is a '{', parse an initializer-list
    auto init = make_ast<Initializer>();
    if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "{") {
        init->kind = Initializer::Kind::List;
        // #213: a braced list is located at its `{`.
        init->span = lex.peek()->span;
        // consume '{'
        lex.next();
        while (true) {
            if (!lex.peek()) { diagnoseMissingCloseBrace(); break; }   // #203
            // handle optional trailing comma before '}'
            if (lex.peek() && lex.peek()->kind() == TokenKind::Punctuator && lex.peek()->lexeme() == "}") {
                lex.next();
                init->trailingComma = false;
                break;
            }

            // parse a clause: optional designators followed by '=' (designationopt)
            InitClause clause;
            // collect designators
            while (lex.peek() && ((lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()=="[") || (lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()=="."))) {
                clause.designators.push_back(parseDesignator());
            }
            // if designators present, expect '='
            if (!clause.designators.empty()) {
                if (!(lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()=="=")) {
                    wvmcc::Diagnostic d;
                    d.severity = wvmcc::Diagnostic::Severity::Error;
                    d.message = "expected '=' after designator in initializer";
                    if (lex.peek()) d.span = lex.peek()->span;
                    diagnostics.push_back(std::move(d));
                } else {
                    lex.next();
                }
            }

            // parse the initializer (could be nested list or expression)
            clause.init = parseInitializer();
            init->clauses.push_back(clause);

            // if next is ',', consume and continue; if next is '}', break
            if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==",") {
                lex.next();
                // if next is '}', it's a trailing comma
                if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()=="}") {
                    init->trailingComma = true;
                    lex.next();
                    break;
                }
                continue;
            }
            // no comma: expect closing '}'
            if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()=="}") {
                lex.next();
                break;
            }
            // unexpected token: try to recover
            if (!lex.peek()) { diagnoseMissingCloseBrace(); break; }   // #203
            lex.next();
        }
        return init;
    }

    // Otherwise parse as an assignment-expression
    init->kind = Initializer::Kind::Expr;
    init->expr = parseAssignmentExpression();
    if (init->expr) init->span = init->expr->span;   // #213: located at its expression
    return init;
}

Designator Parser::parseDesignator() {
    Designator d;
    if (lex.peek()) d.span = lex.peek()->span;
    if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()=="[") {
        // array-index designator
        lex.next();
        auto e = parseConditionalExpression();
        d.kind = Designator::Kind::Index;
        d.index = e;
        expectClose("]");   // #217
            // designator index expression recorded; semantic checks (constantness) moved to Semantic
            return d;
    }
    if (lex.peek() && lex.peek()->kind()==TokenKind::Punctuator && lex.peek()->lexeme()==".") {
        // member designator
        lex.next();
        if (lex.peek() && lex.peek()->kind()==TokenKind::Identifier) {
            d.kind = Designator::Kind::Member;
            d.member = lex.peek()->lexeme();
            d.nameSpan = lex.peek()->span;   // #209
            lex.next();
        } else {
            wvmcc::Diagnostic diag;
            diag.severity = wvmcc::Diagnostic::Severity::Error;
            diag.message = "expected identifier after '.' in designator";
            if (lex.peek()) diag.span = lex.peek()->span;
            diagnostics.push_back(std::move(diag));
        }
        return d;
    }
    return d;
}

} // namespace wvmcc::parser

