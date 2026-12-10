// #190: `wvmcc --ast` terminates on self-referencing and mutually referencing
// struct/union types. A tag met again while its own body is being printed is
// printed as a reference, `<struct name="N" ref="true"/>`, instead of being
// expanded again; every other use prints as before.
//
// Each row runs the real `wvmcc --ast` under a 2 MiB file-size limit, so a
// reintroduced endless expansion is killed (SIGXFSZ) and fails the row quickly
// instead of filling the disk; the ctest TIMEOUT is the last backstop. The
// inputs and their `<input>_ast.xml` live in the test's working directory (the
// build tree) and are removed afterwards.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Expect {
    std::string text;
    int count;  // exact number of occurrences required
};

struct Row {
    const char* name;
    const char* src;
    std::vector<Expect> expects;
};

int count(const std::string& hay, const std::string& needle) {
    int n = 0;
    for (std::size_t p = hay.find(needle); p != std::string::npos;
         p = hay.find(needle, p + needle.size()))
        ++n;
    return n;
}

// Returns 0 when the row passes.
int runRow(const std::string& wvmcc, const Row& row) {
    const std::string stem = std::string("temp_ast190_") + row.name;
    const std::string src = stem + ".c";
    const std::string xml = stem + "_ast.xml";
    std::remove(xml.c_str());
    { std::ofstream(src) << row.src; }

    const std::string cmd = "sh -c 'ulimit -f 2048; exec \"" + wvmcc + "\" --ast " + src +
                            "' >/dev/null 2>&1";
    const int st = std::system(cmd.c_str());
    const int rc = (st == -1) ? 127 : (st >> 8);

    std::string out;
    {
        std::ifstream ifs(xml, std::ios::binary);
        std::ostringstream ss;
        ss << ifs.rdbuf();
        out = ss.str();
    }
    std::remove(src.c_str());
    std::remove(xml.c_str());

    if (rc != 0) {
        std::cerr << row.name << ": wvmcc --ast exited " << rc << " (" << out.size()
                  << " bytes written; 153 = file-size limit hit)\n";
        return 1;
    }
    int bad = 0;
    for (const auto& e : row.expects) {
        const int n = count(out, e.text);
        if (n != e.count) {
            std::cerr << row.name << ": expected " << e.count << " x '" << e.text << "', got " << n
                      << "\n";
            bad = 1;
        }
    }
    if (bad) std::cerr << "---- " << row.name << " output ----\n" << out << "----\n";
    return bad;
}

}  // namespace

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::vector<Row> rows = {
        // A1: the issue's case.
        {"self", "struct N { int v; struct N *next; };\n",
         {{"<struct name=\"N\">", 1}, {"<struct name=\"N\" ref=\"true\"/>", 1},
          {"<Id>next</Id>", 1}}},
        // A2: mutual reference with a forward declaration. Each of the three
        // declarations expands both tags once and refers back to the outer one.
        {"mutual_fwd",
         "struct A;\nstruct B { int v; struct A *a; };\nstruct A { int v; struct B *b; };\n",
         {{"<struct name=\"A\">", 3}, {"<struct name=\"B\">", 3},
          {"<struct name=\"A\" ref=\"true\"/>", 2}, {"<struct name=\"B\" ref=\"true\"/>", 1},
          {"<Id>a</Id>", 3}, {"<Id>b</Id>", 3}}},
        // A3: mutual reference, A first named inside B's member list.
        {"mutual",
         "struct B { int v; struct A *a; };\nstruct A { int v; struct B *b; };\n",
         {{"<struct name=\"A\">", 2}, {"<struct name=\"B\">", 2},
          {"<struct name=\"A\" ref=\"true\"/>", 1}, {"<struct name=\"B\" ref=\"true\"/>", 1},
          {"<Id>a</Id>", 2}, {"<Id>b</Id>", 2}}},
        // A4: union.
        {"union", "union U { int v; union U *p; };\n",
         {{"<union name=\"U\">", 1}, {"<union name=\"U\" ref=\"true\"/>", 1},
          {"<Id>p</Id>", 1}}},
        // A5: the inner definition refers to the enclosing struct.
        {"nested", "struct O { struct I { struct O *o; } i; };\n",
         {{"<struct name=\"O\">", 1}, {"<struct name=\"I\">", 1},
          {"<struct name=\"O\" ref=\"true\"/>", 1}, {"<Id>o</Id>", 1}, {"<Id>i</Id>", 1}}},
        // A6: pointer-to-array member.
        {"ptr_array", "struct P { int v; struct P (*a)[2]; };\n",
         {{"<struct name=\"P\">", 1}, {"<struct name=\"P\" ref=\"true\"/>", 1}}},
        // A7: block scope.
        {"block", "void f(void) { struct L { int v; struct L *n; } x; (void)x; }\n",
         {{"<struct name=\"L\">", 1}, {"<struct name=\"L\" ref=\"true\"/>", 1},
          {"<Id>n</Id>", 1}, {"<Id>x</Id>", 1}}},
        // Controls: no cycle, output as before (no reference printed).
        {"plain", "struct M { int v; };\n",
         {{"<struct name=\"M\">", 1}, {"ref=", 0}, {"<Id>v</Id>", 1}}},
        {"plain_use", "struct M { int v; };\nstruct M x;\n",
         {{"<struct name=\"M\">", 2}, {"ref=", 0}, {"<Id>x</Id>", 1}}},
        {"incomplete", "struct Q;\nstruct Q *q;\n",
         {{"<Spec>struct Q</Spec>", 2}, {"ref=", 0}}},
        {"typedef", "typedef struct T T;\nstruct T { int v; T *next; };\n",
         {{"<struct name=\"T\">", 2}, {"<Spec>T</Spec>", 2}, {"ref=", 0}}},
        {"enum", "enum E { X, Y };\nenum E e;\n",
         {{"<enum name=\"E\">", 2}, {"<Name>X</Name>", 2}, {"ref=", 0}}},
    };

    int failed = 0;
    for (const auto& r : rows) failed += runRow(wvmcc, r);
    if (failed) {
        std::cerr << failed << " of " << rows.size() << " rows failed\n";
        return 1;
    }
    std::cout << "ast-self-reference: " << rows.size() << " rows OK\n";
    return 0;
}
