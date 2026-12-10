// #309: -v reports the generated code size on stderr — one line per function
// for a single translation unit (-c, -ffreestanding) and a total line with the
// function count, the instruction count and the size of the output file.
//
// Drives the real wvmcc binary. The byte count is checked against the size of
// the file wvmcc wrote, and the total against the sum of the per-function
// lines, so the report is compared with something this test does not compute
// from the report itself.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <sstream>
#include <string>

#ifndef WVMCC_EXE
#error "WVMCC_EXE must be defined"
#endif

struct Result { int rc; std::string out; };

// Run `cmd`, capturing stdout and stderr together.
static Result run(const std::string& cmd) {
    Result r{127, {}};
    std::FILE* p = ::popen((cmd + " 2>&1").c_str(), "r");
    if (!p) return r;
    char buf[512];
    while (std::size_t n = std::fread(buf, 1, sizeof buf, p)) r.out.append(buf, n);
    int st = ::pclose(p);
    r.rc = (st == -1) ? 127 : (st >> 8);
    return r;
}

struct Stats {
    std::map<std::string, unsigned long> funcs; // name -> instrs (named lines)
    unsigned long funcLines = 0;                // every `stats: func[` line
    unsigned long funcInstrSum = 0;
    bool hasTotal = false;
    unsigned long totalFuncs = 0, totalInstrs = 0, totalBytes = 0;
};

static Stats parse(const std::string& out) {
    static const std::regex funcRe(R"(^stats: func\[(\d+)\](?: (\S+))?: (\d+) instrs$)");
    static const std::regex totalRe(
        R"(^stats: total: (\d+) functions, (\d+) instrs, (\d+) bytes$)");
    Stats s;
    std::istringstream in(out);
    std::string line;
    std::smatch m;
    while (std::getline(in, line)) {
        if (std::regex_match(line, m, funcRe)) {
            ++s.funcLines;
            s.funcInstrSum += std::stoul(m[3]);
            if (m[2].matched) s.funcs[m[2]] = std::stoul(m[3]);
        } else if (std::regex_match(line, m, totalRe)) {
            s.hasTotal = true;
            s.totalFuncs = std::stoul(m[1]);
            s.totalInstrs = std::stoul(m[2]);
            s.totalBytes = std::stoul(m[3]);
        }
    }
    return s;
}

static int failures = 0;
static void check(bool ok, const std::string& what, const std::string& out) {
    if (ok) return;
    std::cerr << "FAIL: " << what << "\n" << out << "\n";
    ++failures;
}

int main() {
    const std::string exe = WVMCC_EXE;
    const std::string src = "code_stats.c";
    std::ofstream(src) << "int add(int a, int b) { return a + b; }\n"
                          "int twice(int a) { return add(a, a); }\n"
                          "int main(void) { return twice(3) - 6; }\n";

    // Per-TU modes: one line per function plus the total.
    for (const std::string mode : {"-c", "-ffreestanding"}) {
        const std::string outFile = "code_stats_out.wasm";
        std::remove(outFile.c_str());
        const std::string cmd = exe + " " + mode + " -v -o " + outFile + " " + src;
        Result r = run(cmd);
        check(r.rc == 0, mode + " -v: exit status " + std::to_string(r.rc), r.out);
        Stats s = parse(r.out);
        check(s.funcs.count("add") == 1, mode + ": no line for 'add'", r.out);
        check(s.funcs.count("twice") == 1, mode + ": no line for 'twice'", r.out);
        check(s.funcs["add"] > 0 && s.funcs["twice"] > 0,
              mode + ": a function reports 0 instructions", r.out);
        check(s.hasTotal, mode + ": no total line", r.out);
        check(s.totalFuncs == s.funcLines,
              mode + ": function count differs from the number of function lines", r.out);
        check(s.totalInstrs == s.funcInstrSum,
              mode + ": total differs from the sum of the function lines", r.out);
        std::error_code ec;
        const auto onDisk = std::filesystem::file_size(outFile, ec);
        check(!ec && onDisk == s.totalBytes,
              mode + ": byte count differs from the output file's size", r.out);

        // The same input gives the same report.
        Result again = run(cmd);
        check(again.out == r.out, mode + ": report differs between two runs",
              r.out + "---\n" + again.out);

        // Without -v nothing is reported.
        Result quiet = run(exe + " " + mode + " -o " + outFile + " " + src);
        check(quiet.rc == 0 && quiet.out.find("stats:") == std::string::npos,
              mode + " without -v: statistics were printed", quiet.out);
        std::remove(outFile.c_str());
    }

    // Linked output: the total only (a linked module has no names for
    // functions that are not exported).
    {
        const std::string outFile = "code_stats_linked.wasm";
        std::remove(outFile.c_str());
        Result r = run(exe + " -v -o " + outFile + " " + src);
        check(r.rc == 0, "link -v: exit status " + std::to_string(r.rc), r.out);
        Stats s = parse(r.out);
        check(s.hasTotal, "link: no total line", r.out);
        check(s.funcLines == 0, "link: per-function lines were printed", r.out);
        check(s.totalFuncs > 0 && s.totalInstrs > 0, "link: empty total", r.out);
        std::error_code ec;
        const auto onDisk = std::filesystem::file_size(outFile, ec);
        check(!ec && onDisk == s.totalBytes,
              "link: byte count differs from the output file's size", r.out);
        std::remove(outFile.c_str());
    }

    std::remove(src.c_str());
    if (failures) return 1;
    std::cout << "code_stats_test: OK\n";
    return 0;
}
