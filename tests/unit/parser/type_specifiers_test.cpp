// Unit test: ensure type-specifier sequences are parsed and printed
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstdio>
#include "pp/Preprocessor.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "parser/ASTPrinter.hpp"

using namespace wvmcc;
using namespace wvmcc::parser;

int main() {
    const std::string fname = "temp_type_specifiers_test.c";
    {
        std::ofstream ofs(fname);
        ofs << "unsigned long int a;\n";
        ofs << "long double b;\n";
        ofs << "const volatile int c;\n";
        ofs << "inline int f() { return 0; }\n";
        ofs << "enum E { A, B = 3, C } e1;\n";
        // #241: a later declaration that uses an existing enum type by tag is a
        // reference, not a duplicate definition — must parse cleanly.
        ofs << "enum E e2;\n";
        ofs << "enum { X = 1, Y, };\n";
        // C17 §6.7.2.3p3: `enum identifier` without an enumerator list is only
        // legal after the type is complete (LANG-6.7.2.3-03), so a bare forward
        // declaration is not accepted — use a complete definition instead.
        ofs << "enum F { Z };\n";
        // C17 §6.7.2: the _Bool type specifier. (_Complex and _Imaginary are
        // rejected since #175: wvmcc has no complex or imaginary types.)
        ofs << "_Bool flag;\n";
    }

    Preprocessor pp;
    if (!pp.open(fname)) { std::remove(fname.c_str()); return 2; }
    Lexer lex(pp);
    Parser parser(lex);
    auto tu = parser.parseTranslationUnit();
    if (!tu) { std::remove(fname.c_str()); return 3; }

    // no diagnostics expected
    if (!parser.getDiagnostics().empty()) {
        for (auto &d : parser.getDiagnostics()) std::cerr << "diag: " << d.message << "\n";
        std::remove(fname.c_str());
        return 4;
    }

    std::ostringstream os;
    ASTPrinter p(os);
    p.print(tu);
    std::string out = os.str();

    // Check for presence of expected specifier text
    if (out.find("unsigned") == std::string::npos) { std::remove(fname.c_str()); return 5; }
    if (out.find("long") == std::string::npos) { std::remove(fname.c_str()); return 6; }
    if (out.find("long") == std::string::npos || out.find("double") == std::string::npos) { std::remove(fname.c_str()); return 7; }
    if (out.find("const") == std::string::npos || out.find("volatile") == std::string::npos) { std::remove(fname.c_str()); return 8; }
    if (out.find("inline") == std::string::npos) { std::remove(fname.c_str()); return 9; }
    if (out.find("name=\"E\"") == std::string::npos && out.find("<enum>") == std::string::npos) { std::remove(fname.c_str()); return 10; }
    if (out.find("<Name>A</Name>") == std::string::npos || out.find("<Name>B</Name>") == std::string::npos || out.find("<Name>C</Name>") == std::string::npos) { std::remove(fname.c_str()); return 11; }
    if (out.find("<Name>X</Name>") == std::string::npos || out.find("<Name>Y</Name>") == std::string::npos) { std::remove(fname.c_str()); return 12; }
    if (out.find("enum F") == std::string::npos && out.find("name=\"F\"") == std::string::npos) { std::remove(fname.c_str()); return 13; }
    if (out.find("_Bool") == std::string::npos) { std::cerr << "_Bool not found in AST output\n"; std::remove(fname.c_str()); return 14; }

    std::cout << "type-specifiers-test: OK" << std::endl;
    std::remove(fname.c_str());
    return 0;
}
