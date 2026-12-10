// #300: the shadow stack (mem[1]) grows upward from 0 and mem[1] grows on
// demand. Built and run freestanding (the module defines __wvmcc_stack_grow)
// and linked (the linker synthesizes it):
//   R1 recursion far past the first page, R2 a VLA larger than mem[1] held,
//   R3 a variadic spill across the end of mem[1], R7 an object at mem[1]
//   address 0 is not null, R8 mem[1] grows and never shrinks; R4 a maximum
//   from --max-memory=1:<pages> traps with `unreachable`; R5 an argv block
//   larger than one page (linked); R6 a longjmp across frames puts SP back to
//   the frame's end (linked).
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

static int failures = 0;
#define EXPECT(cond, msg)                                                     \
    do {                                                                      \
        if (!(cond)) { std::fprintf(stderr, "FAIL: %s (%s:%d)\n", msg,        \
                                    __FILE__, __LINE__); ++failures; }        \
    } while (0)

static int run(const std::string& cmd) {
    int rc = std::system(cmd.c_str());
    return (rc == -1) ? 127 : (rc >> 8);
}

// Exit 0 when every step holds; otherwise the number of the first that does not.
static const char* kGrow = R"C(
#include <stdarg.h>
extern unsigned long __stack_pointer;
static unsigned long pages(void) { return (unsigned long)__builtin_wvmcc_memory_size(1); }
static int deep(int n) {                          /* R1 */
    volatile char buf[1024];
    buf[0] = (char)n; buf[1023] = (char)n;
    if (n == 0) return 0;
    int r = deep(n - 1);
    return r + (buf[0] == (char)n && buf[1023] == (char)n ? 0 : 1);
}
static int big_vla(unsigned long n) {             /* R2 */
    char a[n];
    a[0] = 1; a[n - 1] = 2;
    return a[0] + a[n - 1] == 3 ? 0 : 1;
}
static long sum(int k, ...) {
    va_list ap; va_start(ap, k);
    long s = 0;
    for (int i = 0; i < k; i++) s += va_arg(ap, long);
    va_end(ap);
    return s;
}
static int spill_across(void) {                   /* R3 */
    unsigned long room = pages() * 65536UL - __stack_pointer;
    char pad[room - 16];                          /* 16 bytes left; 8 longs need 64 */
    pad[0] = 0;
    unsigned long before = pages();
    if (sum(8, 1L, 2L, 3L, 4L, 5L, 6L, 7L, 8L) != 36) return 1;
    return pages() > before ? 0 : 2;
}
int main(void) {
    volatile char first = 1;                      /* R7 */
    char *p = (char *)&first;
    if (p == 0 || ((unsigned long)p >> 60) != 1) return 1;
    if (pages() != 1) return 2;                   /* starts at one page */
    if (deep(4096) != 0) return 3;
    unsigned long after = pages();
    if (after < 64) return 4;                     /* grew to >= 4 MiB */
    if (big_vla(8UL << 20) != 0) return 5;
    if (pages() < 128) return 6;                  /* R8: grew again ... */
    if (pages() < after) return 7;                /* ... and never shrinks */
    if (spill_across() != 0) return 8;
    return 0;
}
)C";

static const char* kLimit = R"C(
static int deep(int n) { volatile char buf[1024]; buf[0] = (char)n; return n ? deep(n - 1) + buf[0] - (char)n : 0; }
int main(void) { return deep(4096); }
)C";

static const char* kArgv = R"C(
#include <string.h>
int main(int argc, char **argv) {
    if (argc != 61) return 1;
    for (int i = 1; i < argc; i++) {
        if (strlen(argv[i]) != 4000) return 2;
        if (argv[i][0] != 'a' + (i % 26) || argv[i][3999] != 'a' + (i % 26)) return 3;
    }
    if (argv[argc] != 0) return 4;
    return __builtin_wvmcc_memory_size(1) >= 4 ? 0 : 5;
}
)C";

static const char* kSetjmp = R"C(
#include <setjmp.h>
extern unsigned long __stack_pointer;
static jmp_buf jb;
static unsigned long at_site;
static int depth(int n) { volatile char b[256]; b[0] = (char)n; if (n == 0) longjmp(jb, 7); return depth(n - 1) + b[0]; }
static unsigned long probe(void) { volatile char b[64]; b[0] = 1; return (unsigned long)&b[0]; }
int main(void) {
    volatile int x = 0;
    unsigned long p1 = probe();
    switch (setjmp(jb)) {
    case 0: at_site = __stack_pointer; depth(200); return 1;
    case 7: break;
    default: return 2;
    }
    if (__stack_pointer != at_site) return 3;     /* back to this frame's end */
    if (probe() != p1) return 4;                   /* the stack is reused */
    return x;
}
)C";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string inc = " -isystem " RUNTIME_INCDIR;
    const std::string libs = " -L " RUNTIME_LIBDIR;

    std::ofstream("t300_grow.c") << kGrow;
    std::ofstream("t300_limit.c") << kLimit;
    std::ofstream("t300_argv.c") << kArgv;
    std::ofstream("t300_setjmp.c") << kSetjmp;
    EXPECT(run(wvmcc + " -ffreestanding" + inc + " t300_grow.c -o t300_grow_fs.wasm") == 0, "grow: freestanding build");
    EXPECT(run(wvmcc + inc + " t300_grow.c" + libs + " -o t300_grow_ln.wasm") == 0, "grow: linked build");
    EXPECT(run(wvmcc + " -ffreestanding --max-memory=1:2 t300_limit.c -o t300_limit_fs.wasm") == 0, "limit: freestanding build");
    EXPECT(run(wvmcc + " --max-memory=1:2 t300_limit.c" + libs + " -o t300_limit_ln.wasm") == 0, "limit: linked build");
    EXPECT(run(wvmcc + " -ffreestanding t300_limit.c -o t300_nolimit.wasm") == 0, "limit: build without a maximum");
    EXPECT(run(wvmcc + inc + " t300_argv.c" + libs + " -o t300_argv.wasm") == 0, "argv: build");
    EXPECT(run(wvmcc + inc + " t300_setjmp.c" + libs + " -o t300_setjmp.wasm") == 0, "setjmp: build");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t300_grow_fs.wasm") == 0, "R1-R3, R7, R8 freestanding");
    EXPECT(run(vm + "t300_grow_ln.wasm") == 0, "R1-R3, R7, R8 linked");
    // R4: past the maximum the grow helper traps; WasmVM reports unreachable, exit 255.
    EXPECT(run(vm + "t300_limit_fs.wasm 2> t300_limit_fs.err") == 255, "R4 freestanding traps");
    EXPECT(run(vm + "t300_limit_ln.wasm 2> t300_limit_ln.err") == 255, "R4 linked traps");
    EXPECT(run("grep -q 'unreachable' t300_limit_fs.err") == 0, "R4 freestanding: unreachable");
    EXPECT(run("grep -q 'unreachable' t300_limit_ln.err") == 0, "R4 linked: unreachable");
    // Control: without the maximum the same recursion completes, so R4's trap
    // comes from the maximum, not from something else.
    EXPECT(run(vm + "t300_nolimit.wasm") == 0, "R4 control: no maximum, no trap");
    // R5: 60 arguments of 4000 bytes, about 240 KiB of argv. The command goes
    // in a script file: std::system hands its whole string to `sh -c` as one
    // argument, and Linux caps a single argument at 128 KiB (E2BIG, "Argument
    // list too long"), so sh itself would never start. The script passes the
    // 60 arguments to wasmvm separately.
    std::string args;
    for (int i = 1; i <= 60; ++i) args += " " + std::string(4000, (char)('a' + i % 26));
    std::ofstream("t300_argv.sh") << vm << "t300_argv.wasm" << args << "\n";
    EXPECT(run("sh t300_argv.sh") == 0, "R5 argv larger than one page");
    EXPECT(run(vm + "t300_setjmp.wasm") == 0, "R6 longjmp restores SP to the frame's end");
#endif

    for (const char* f : {"t300_grow.c", "t300_limit.c", "t300_argv.c", "t300_setjmp.c",
                          "t300_grow_fs.wasm", "t300_grow_ln.wasm", "t300_limit_fs.wasm",
                          "t300_limit_ln.wasm", "t300_nolimit.wasm", "t300_argv.wasm",
                          "t300_setjmp.wasm", "t300_limit_fs.err", "t300_limit_ln.err",
                          "t300_argv.sh"}) {
        std::remove(f);
    }
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all stack-grow tests passed\n";
    return 0;
#endif
}
