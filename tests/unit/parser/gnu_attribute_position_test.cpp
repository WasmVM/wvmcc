// #154: a GNU attribute between declaration specifiers (`extern
// __attribute__((...)) int x;`) is not an accepted position. It used to be
// reported as "unexpected token 'int' in translation unit, synchronizing" at
// the type token; it is now an error at the `__attribute__` token that names
// the position. The three accepted positions (#38) still parse cleanly.
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

static int failures = 0;
#define EXPECT(cond, msg)                                                     \
    do {                                                                      \
        if (!(cond)) { std::fprintf(stderr, "FAIL: %s\n    %s (%s:%d)\n",    \
                                    msg, src.c_str(), __FILE__, __LINE__);    \
                       ++failures; }                                          \
    } while (0)

static std::vector<Diagnostic> parse(const std::string& src) {
    const std::string fname = "temp_gnu_attribute_position_test.c";
    { std::ofstream(fname) << src << "\nint probe(void){ return 0; }\n"; }
    Preprocessor pp;
    if (!pp.open(fname)) { std::remove(fname.c_str()); std::exit(2); }
    Lexer lex(pp);
    Parser parser(lex);
    parser.parseTranslationUnit();
    std::remove(fname.c_str());
    return parser.getDiagnostics();
}

int main() {
    // The issue's rejected rows, plus a typedef-name as the type that follows.
    const std::vector<std::string> rejected = {
        "extern __attribute__((wvmcc_memidx(3))) unsigned long long a[1];",
        "static __attribute__((wvmcc_memidx(3))) unsigned long long a[1];",
        "const __attribute__((wvmcc_memidx(3))) unsigned long long a[1] = {0};",
        "extern __attribute__((visibility(\"default\"))) int v;",
        "static __attribute__((visibility(\"default\"))) int f(void){ return 1; }",
        "typedef unsigned long long ull_t; extern __attribute__((wvmcc_memidx(3))) ull_t a[1];",
    };
    for (const auto& src : rejected) {
        auto diags = parse(src);
        EXPECT(!diags.empty(), "rejected: at least one diagnostic");
        if (diags.empty()) continue;
        const auto& d = diags[0];
        EXPECT(d.severity == Diagnostic::Severity::Error, "rejected: first diagnostic is an error");
        EXPECT(d.message.find("between declaration specifiers") != std::string::npos,
               "rejected: first diagnostic names the position");
        EXPECT(d.message.find("unexpected token") == std::string::npos,
               "rejected: first diagnostic is not the synchronizing fallback");
        EXPECT(d.hint.find("__attribute__") != std::string::npos, "rejected: hint names __attribute__");
        // Points at the `__attribute__` token (1-based column).
        const int wantCol = (int)src.find("__attribute__") + 1;
        EXPECT(d.span && d.span->begin.line == 1 && d.span->begin.column == wantCol,
               "rejected: span begins at __attribute__");
        if (d.span && d.span->begin.column != wantCol) {
            std::fprintf(stderr, "    span col %d, want %d\n", d.span->begin.column, wantCol);
        }
    }

    // Positive control: the accepted positions produce no diagnostic at all.
    const std::vector<std::string> accepted = {
        "__attribute__((wvmcc_memidx(3))) extern unsigned long long a[1];",
        "extern unsigned long long __attribute__((wvmcc_memidx(3))) a[1];",
        "extern unsigned long long a[1] __attribute__((wvmcc_memidx(3)));",
        "static int __attribute__((visibility(\"default\"))) f(void){ return 1; }",
        "extern int __attribute__((import_module(\"sys_proc\"), import_name(\"argc\"))) proc_argc(void);",
    };
    for (const auto& src : accepted) {
        auto diags = parse(src);
        EXPECT(diags.empty(), "accepted: no diagnostic");
        for (const auto& d : diags) std::fprintf(stderr, "    got: %s\n", d.message.c_str());
    }

    // Struct members take GNU attributes in the file-scope positions plus
    // after each struct-declarator (so after a bit-field width). Unknown
    // names are ignored: no diagnostic, and every member is still recorded.
    const std::vector<std::pair<std::string, std::vector<std::string>>> memberAccepted = {
        {"struct S { __attribute__((dummy)) int z; };", {"z"}},
        {"struct S { unsigned long __attribute__((dummy)) z; };", {"z"}},
        {"struct S { unsigned long z __attribute__((dummy)); };", {"z"}},
        {"struct S { int z : 3 __attribute__((dummy)); };", {"z"}},
        {"struct S { int a __attribute__((dummy)), b : 2 __attribute__((dummy)), c; int d; };",
         {"a", "b", "c", "d"}},
        {"struct S { int __attribute__((aligned(8))) *p __attribute__((packed)); int q; };", {"p", "q"}},
    };
    for (const auto& [src, wantNames] : memberAccepted) {
        const std::string fname = "temp_gnu_attribute_position_test.c";
        { std::ofstream(fname) << src << "\n"; }
        Preprocessor pp;
        if (!pp.open(fname)) { std::remove(fname.c_str()); std::exit(2); }
        Lexer lex(pp);
        Parser parser(lex);
        auto tu = parser.parseTranslationUnit();
        std::remove(fname.c_str());
        EXPECT(parser.getDiagnostics().empty(), "member accepted: no diagnostic");
        for (const auto& d : parser.getDiagnostics()) std::fprintf(stderr, "    got: %s\n", d.message.c_str());
        std::vector<std::string> names;
        if (tu && !tu->externals.empty()) {
            if (auto decl = std::get_if<DeclarationPtr>(&tu->externals[0]->decl); decl && *decl) {
                for (const auto& ts : (*decl)->specifiers.typeSpecifiers) {
                    if (!ts.su) continue;
                    for (const auto& m : ts.su->members)
                        for (const auto& sd : m.declarators) {
                            const Declarator* dr = sd.declarator.get();
                            while (dr && dr->kind != Declarator::Kind::Identifier)
                                dr = (dr->inner && *dr->inner) ? dr->inner->get() : nullptr;
                            names.push_back(dr ? dr->id.name : "?");
                        }
                }
            }
        }
        EXPECT(names == wantNames, "member accepted: every member recorded");
    }

    // The wvmcc_* placement attributes mean nothing on a member and are
    // rejected, at the `__attribute__` token; so is the #154 position between
    // two specifiers. The following member still parses (recovery).
    const std::vector<std::pair<std::string, std::string>> memberRejected = {
        {"struct T { int a __attribute__((wvmcc_memspace(3))); int ok; };",
         "wvmcc_memspace is allowed only on a struct or union definition or on a typedef of a scalar type"},
        {"struct T { int __attribute__((wvmcc_memidx(2))) b; int ok; };",
         "wvmcc_memidx is allowed only on a file-scope declaration"},
        {"struct T { __attribute__((wvmcc_memidx(2))) int b; int ok; };",
         "wvmcc_memidx is allowed only on a file-scope declaration"},
        {"struct T { unsigned __attribute__((dummy)) long c; int ok; };",
         "attribute specifier is not allowed between declaration specifiers"},
    };
    for (const auto& [src, wantMsg] : memberRejected) {
        auto diags = parse(src);
        EXPECT(diags.size() == 1, "member rejected: exactly one diagnostic");
        if (diags.size() != 1)
            for (const auto& d : diags) std::fprintf(stderr, "    got: %s\n", d.message.c_str());
        if (diags.empty()) continue;
        const auto& d = diags[0];
        EXPECT(d.severity == Diagnostic::Severity::Error && d.message == wantMsg,
               "member rejected: the expected error");
        const int wantCol = (int)src.find("__attribute__") + 1;
        EXPECT(d.span && d.span->begin.line == 1 && d.span->begin.column == wantCol,
               "member rejected: span begins at __attribute__");
    }

    if (failures == 0) std::cout << "all gnu-attribute-position tests passed\n";
    return failures == 0 ? 0 : 1;
}
