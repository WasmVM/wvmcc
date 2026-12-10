// #163: libc malloc grows mem[0] on demand with memory.grow. Past the start-up
// size it still hands out usable memory; when growth fails — the memory's
// --max-memory maximum, or a size that overflows — it returns NULL with errno
// ENOMEM instead of handing back a block it cannot back, and a failed request
// leaves the allocator usable. aligned_alloc gives back its alignment padding
// when the allocation fails.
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

// No maximum: three 64 KiB blocks go well past the start-up page of mem[0];
// each one's first and last byte must hold what was written. Then sizes that
// overflow fail cleanly, and a small block still works afterwards.
// Exit 0 on success, otherwise the number of the first failed step.
static const char* kGrow =
    "#include <stdlib.h>\n"
    "#include <errno.h>\n"
    "int main(void){\n"
    "    char *b[3];\n"
    "    for (int i = 0; i < 3; ++i) {\n"
    "        b[i] = malloc(65536);\n"
    "        if (!b[i]) return 1;\n"
    "        b[i][0] = (char)(i + 1); b[i][65535] = (char)(i + 11);\n"
    "    }\n"
    "    for (int i = 0; i < 3; ++i)\n"
    "        if (b[i][0] != i + 1 || b[i][65535] != i + 11) return 2;\n"
    "    errno = 0;\n"
    "    if (malloc((size_t)-1) != 0) return 3;\n"
    "    if (errno != ENOMEM) return 4;\n"
    "    errno = 0;\n"
    "    if (malloc((size_t)-1 - 64) != 0) return 5;\n"
    "    if (errno != ENOMEM) return 6;\n"
    "    char *s = malloc(16);\n"
    "    if (!s) return 7;\n"
    "    s[15] = 1;\n"
    "    return 0;\n"
    "}\n";

// Linked with --max-memory=0:8: a request that cannot fit under the maximum
// returns NULL with ENOMEM, a small one still succeeds, and a failed
// aligned_alloc leaves the cursor where it was (the next block follows the
// previous one directly).
static const char* kLimit =
    "#include <stdlib.h>\n"
    "#include <errno.h>\n"
    "int main(void){\n"
    "    char *a = malloc(1024);\n"
    "    if (!a) return 1;\n"
    "    a[1023] = 1;\n"
    "    errno = 0;\n"
    "    if (malloc(16ul * 65536) != 0) return 2;\n"
    "    if (errno != ENOMEM) return 3;\n"
    "    char *b = malloc(1024);\n"
    "    if (!b) return 4;\n"
    "    b[1023] = 2;\n"
    "    char *p1 = malloc(8);\n"
    "    if (!p1) return 5;\n"
    "    errno = 0;\n"
    "    if (aligned_alloc(4096, 16ul * 65536) != 0) return 6;\n"
    "    if (errno != ENOMEM) return 7;\n"
    "    char *p2 = malloc(8);\n"
    "    if (p2 != p1 + 8) return 8;\n"
    "    return 0;\n"
    "}\n";

int main() {
    const std::string wvmcc = WVMCC_EXE;
    const std::string libs = " -isystem " RUNTIME_INCDIR " -L " RUNTIME_LIBDIR " -lc";

    std::ofstream("t163_grow.c") << kGrow;
    std::ofstream("t163_limit.c") << kLimit;
    EXPECT(run(wvmcc + " t163_grow.c" + libs + " -o t163_grow.wasm") == 0, "build grow");
    EXPECT(run(wvmcc + " --max-memory=0:8 t163_limit.c" + libs + " -o t163_limit.wasm") == 0,
           "build limit");

#ifdef WASMVM_EXE
    const std::string vm = std::string("'") + WASMVM_EXE + "' ";
    EXPECT(run(vm + "t163_grow.wasm") == 0,
           "malloc past the start-up page; overflowing sizes give NULL/ENOMEM");
    EXPECT(run(vm + "t163_limit.wasm") == 0,
           "--max-memory: NULL/ENOMEM, still usable, aligned_alloc rolls back");
#endif

    for (const char* f : {"t163_grow.c", "t163_limit.c", "t163_grow.wasm", "t163_limit.wasm"})
        std::remove(f);
    if (failures != 0) return 1;
#ifndef WASMVM_EXE
    // Every behaviour check runs the programs; without wasmvm none ran, so
    // report a skip (CMake's SKIP_RETURN_CODE), not a pass.
    std::cout << "SKIP: run checks (wasmvm not found at configure)\n";
    return 77;
#else
    std::cout << "all malloc-grow tests passed\n";
    return 0;
#endif
}
