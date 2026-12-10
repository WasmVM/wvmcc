// M2-11: minimum allocator — bump from __heap_base, no-op free.
//
// __heap_base is imported by the linker's crt0. We track a running
// offset and hand out aligned slabs. When a slab would end past the
// current end of mem[0], mem[0] is grown (#163) by exactly the pages it
// needs; if it cannot grow that far — the memory's --max-memory maximum,
// or a size that does not fit at all — malloc returns NULL with errno
// ENOMEM and nothing is handed out. Real allocator (reuse on free)
// deferred to a follow-up milestone.
//
// Assumption: malloc owns the tail of mem[0]. The pages a grow adds are
// taken to follow the cursor directly, so no other code in the same
// module may grow mem[0]; if something did, malloc would hand out its
// pages. (Owner decision on #163: an embedder's GC heap lives in its own
// memory, mem[4].)

#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stddef.h>
#include <limits.h>

#ifndef SIZE_MAX
#define SIZE_MAX ULONG_MAX
#endif

// __heap_base is imported as a Wasm global (i64) holding the address
// where the linker placed the start of the heap. We read its value
// directly — *not* its address (Wasm globals don't live in linear
// memory). The running offset is kept in another file-scope long.
extern unsigned long __heap_base;
static unsigned long __heap_offset = 0;

#define __WVMCC_PAGE 65536ul

/* Make sure mem[0] reaches `end`, growing it by the pages that are
   missing. Returns 0 when it cannot grow that far. */
static int heap_reserve(unsigned long end) {
    unsigned long have = (unsigned long)__builtin_wvmcc_memory_size(0) * __WVMCC_PAGE;
    if (end <= have) return 1;
    unsigned long need = end - have;
    unsigned long pages = need / __WVMCC_PAGE + (need % __WVMCC_PAGE != 0);
    return __builtin_wvmcc_memory_grow(0, pages) != -1;
}

void *malloc(size_t size) {
    if (size == 0) return (void *)0;
    /* 8-byte align. A size that does not survive the rounding, or whose
       slab would end past the address space, can never be backed: fail it
       here rather than wrap round to a small slab. */
    if (size > SIZE_MAX - 7) { errno = ENOMEM; return (void *)0; }
    size = (size + 7) & ~(size_t)7;
    unsigned long p = __heap_base + __heap_offset;
    if (size > ULONG_MAX - p) { errno = ENOMEM; return (void *)0; }
    if (!heap_reserve(p + size)) { errno = ENOMEM; return (void *)0; }
    __heap_offset += size;
    return (void *)p;
}

void *aligned_alloc(size_t alignment, size_t size) {
    if (alignment == 0) return (void *)0;
    /* 7.22.3.1: the requested alignment must be supported; for the bump
       allocator we simply advance the running offset so the next slab's
       in-memory address is a multiple of `alignment`. (The pointer's low
       bits carry the mem offset; the high-nibble tag is untouched by the
       modulo.) If the allocation then fails, the padding is given back. */
    unsigned long saved = __heap_offset;
    unsigned long base = __heap_base + __heap_offset;
    unsigned long misalign = base % alignment;
    if (misalign) __heap_offset += (alignment - misalign);
    void *p = malloc(size);
    if (!p) __heap_offset = saved;
    return p;
}

void free(void *ptr) {
    /* No-op: bump allocator never reclaims. Memory is freed at process
       exit. This is a documented M2 limitation. */
    (void)ptr;
}

void *calloc(size_t n, size_t sz) {
    if (n != 0 && sz > SIZE_MAX / n) {
        errno = ENOMEM;
        return (void *)0;
    }
    size_t total = n * sz;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size) {
    if (ptr == (void *)0) return malloc(size);
    if (size == 0) { free(ptr); return (void *)0; }
    void *np = malloc(size);
    if (!np) return (void *)0;
    /* No per-block size metadata in a bump allocator — copy `size`
       bytes from the old block. For shrinks this matches realloc's
       contract; for grows the tail is garbage but the front bytes
       (up to min(old, new)) are preserved, which is what callers rely
       on. */
    memcpy(np, ptr, size);
    return np;
}
