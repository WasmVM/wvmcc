/* tests/standard/libc/setjmp/longjmp_nested.c — LIBC-setjmp-longjmp-02. Verify=exit.
 * 7.13.2.1p2: the jump goes to the environment the given jmp_buf names, so an
 * intervening function that has its own setjmp is passed through, not caught.
 *
 * setjmp is used only in contexts 7.13.1.1p4 permits, and only the resume path
 * returns 42, so a resume that never runs cannot pass by returning some other
 * way (#181). */
#include <setjmp.h>

static jmp_buf outer, inner;
static int order;

static void bottom(void) { longjmp(outer, 5); }

static void middle(void) {
    if (setjmp(inner)) { order = 99; return; }   /* must not be entered */
    order = 1;
    bottom();
    order = 100;
}

static int run(void) {
    switch (setjmp(outer)) {
    case 0: middle(); return 1;
    case 5: return order == 1 ? 42 : 3;   /* the middle frame's setjmp never fired */
    default: return 2;
    }
}

int main(void) { return run() == 42 ? 0 : 1; }
