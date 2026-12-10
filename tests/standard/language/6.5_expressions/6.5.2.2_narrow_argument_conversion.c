/*
 * 6.5.2.2p7: with a prototype, each argument is converted, as if by
 * assignment, to the type of its parameter. #249: an argument to a char or
 * short parameter reached the callee unconverted (`pf(300)` with an
 * `unsigned char` parameter saw 300).
 *
 * Each callee returns its parameter as an int, so the value the parameter
 * holds is checked directly. Expected values are written as constants;
 * host cc gives the same. The plain char row compares with the cast
 * `(char)200`, which is right for either signedness of char.
 */
#include <stdarg.h>

static int puc(unsigned char x) { return (int)x; }
static int psc(signed char x) { return (int)x; }
static int pc(char x) { return (int)x; }
static int pus(unsigned short x) { return (int)x; }
static int pss(short x) { return (int)x; }
static int pcuc(const unsigned char x) { return (int)x; }
static int ptwo(int a, unsigned char b) { return a * 1000 + (int)b; }

/* a variadic function: its named parameter is narrow, the rest promote */
static int pva(signed char first, ...) {
    va_list ap;
    va_start(ap, first);
    int next = va_arg(ap, int);
    va_end(ap);
    return (int)first * 1000 + next;
}

typedef int (*fuc_t)(unsigned char);
typedef int (*fss_t)(short);

/* controls */
static int pi(int x) { return x; }
static long pl(long x) { return x; }
static int pold();
static int pold(x) int x; { return x; }

int main(int argc, char **argv) {
    (void)argv;
    int k = argc + 298;                 /* 299 at run time (argc is 1) */
    if (k != 299) return 99;

    /* direct calls, constant arguments */
    if (puc(300) != 44) return 1;
    if (psc(200) != -56) return 2;
    if (pc(200) != (char)200) return 3;
    if (pus(70000) != 4464) return 4;
    if (pss(40000) != -25536) return 5;
    if (pcuc(300) != 44) return 6;
    if (ptwo(7, 300) != 7044) return 7;

    /* direct calls, values computed at run time */
    if (puc(k + 1) != 44) return 11;
    if (psc(k - 99) != -56) return 12;
    if (pss(k * 200) != -5736) return 13;
    if (pus(-k) != 65237) return 14;

    /* calls through a function pointer (typedefs: a block-scope `int
       (*f)(short)` declarator is still mishandled, #230) */
    fuc_t fuc = puc;
    fss_t fss = pss;
    if (fuc(300) != 44) return 21;
    if (fuc(k + 1) != 44) return 22;
    if (fss(40000) != -25536) return 23;

    /* a variadic function's named narrow parameter; the variadic one is
       promoted, not narrowed */
    if (pva(200, 300) != -56 * 1000 + 300) return 31;

    /* controls: int and long parameters, a call with no prototype in scope */
    if (pi(300) != 300) return 41;
    if (pl(5000000000L) != 5000000000L) return 42;
    if (pold(300) != 300) return 43;
    return 0;
}
