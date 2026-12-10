/* #229 — 6.6p9: an integer constant cast to a pointer type is an address
 * constant, so it may initialize a pointer with static storage duration;
 * the result of the conversion is implementation-defined (6.3.2.3p5). Such a
 * pointer used to be left null; null pointer constants and SIG_DFL (the
 * controls below) are 0 either way.
 *
 * Each row is written three times: a file-scope object and a block-scope
 * static (both encoded by the compiler) and an automatic object (converted
 * by the generated code at run time). All three must have the expected bits,
 * which are host cc's (Apple clang 21, -std=c17): a signed value is
 * sign-extended and an unsigned one zero-extended to the 8-byte pointer.
 * For a function pointer only the stored value is checked (and comparison):
 * (fp)-1 is not a function and is never called. Function pointer types are
 * written with a typedef (a block-scope `static void (*p)(int)` is #230).
 * Verify=exit: 0 on success, otherwise the first failing row's number. */
#include <signal.h>
#include <string.h>

typedef void (*fp)(int);
int x;
static int *ax = &x;                   /* control: an address constant */

static fp s_a = (fp)-1;
static fp s_b = (fp)1;
static int * s_c = (int *)16;
static char * s_d = (char *)(8 + 8);
static void * s_e = (void *)4294967295u;
static int * s_f = (int *)(unsigned)-1;
static void * s_g = (void *)(short)-2;
static int * s_h = (int *)(void *)-16;
static fp s_se = SIG_ERR;
static fp s_si = SIG_IGN;
static fp s_sd = SIG_DFL;
static void * s_n1 = 0;
static void * s_n2 = (void *)0;
static fp s_n3 = (fp)0;

static unsigned long long bits(const void *p, size_t n)
{
    unsigned long long b = 0;
    memcpy(&b, p, n);
    return b;
}

#define ROW(n, T, E, want)                                                \
    do {                                                                  \
        T a = E;                                                          \
        static T ls = E;                                                  \
        ++row;                                                            \
        if (bits(&s_##n, sizeof s_##n) != want##ull) return row;          \
        if (bits(&ls, sizeof ls) != want##ull) return row;                \
        if (bits(&a, sizeof a) != want##ull) return row;                  \
    } while (0)

int main(void)
{
    int row = 0;
    ROW(a, fp, (fp)-1, 0xffffffffffffffff);
    ROW(b, fp, (fp)1, 0x1);
    ROW(c, int *, (int *)16, 0x10);
    ROW(d, char *, (char *)(8 + 8), 0x10);
    ROW(e, void *, (void *)4294967295u, 0xffffffff);
    ROW(f, int *, (int *)(unsigned)-1, 0xffffffff);
    ROW(g, void *, (void *)(short)-2, 0xfffffffffffffffe);
    ROW(h, int *, (int *)(void *)-16, 0xfffffffffffffff0);
    ROW(se, fp, SIG_ERR, 0xffffffffffffffff);
    ROW(si, fp, SIG_IGN, 0x1);
    ROW(sd, fp, SIG_DFL, 0x0);
    ROW(n1, void *, 0, 0x0);
    ROW(n2, void *, (void *)0, 0x0);
    ROW(n3, fp, (fp)0, 0x0);
    ++row;
    if (s_se != SIG_ERR || s_si != SIG_IGN || s_sd != SIG_DFL) return row;
    ++row;
    if (s_a != (fp)-1 || (long)s_a != -1) return row;
    ++row;
    if (ax != &x) return row;
    return 0;
}
