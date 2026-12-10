/* tests/standard/libc/setjmp/longjmp_loop_condition.c — #199. Verify=exit.
 * 7.13.2.1p4: after longjmp, execution continues as if the setjmp call had just
 * returned. When setjmp is the controlling expression of a do statement, or the
 * condition of a for statement with a clause-1, that is the condition: the do
 * body and clause-1 (6.8.5.3) must not run again. Each row puts setjmp in one of
 * the 7.13.1.1p4 forms, jumps back once, and checks how many times the body or
 * clause-1 ran. D4 and F5 add a second setjmp in the body and jump to that one:
 * the loop must resume in the body, not at its condition. One row per line. */
#include <setjmp.h>

static jmp_buf env, inner;
static int body, n, caught;
static void jump(void) { longjmp(env, 3); }
static void jump_inner(void) { longjmp(inner, 5); }

static int d1(void) { body = 0; n = 0; do { body++; if (n++ == 1) jump(); } while (setjmp(env) == 0); return body == 2 && n == 2; } /* D1 do, == constant */
static int d2(void) { body = 0; n = 0; do { body++; if (n++ == 1) jump(); } while (!setjmp(env)); return body == 2 && n == 2; }     /* D2 do, ! */
static int d3(void) { body = 0; n = 0; do { body++; } while (setjmp(env)); if (n++ == 0) jump(); return body == 2 && n == 2; }      /* D3 do, entire */
static int f1(void) { body = 0; n = 0; for (body++; setjmp(env) == 0; ) { if (n++ == 0) jump(); } return body == 1 && n == 1; }    /* F1 for clause-1, == constant */
static int f2(void) { body = 0; n = 0; for (body++; !setjmp(env); ) { if (n++ == 0) jump(); } return body == 1 && n == 1; }        /* F2 for clause-1, ! */
static int f3(void) { body = 0; n = 0; for (body++; setjmp(env); ) { break; } if (n++ == 0) jump(); return body == 1 && n == 2; } /* F3 for clause-1, entire */
static int f4(void) { n = 0; for (int i = (body = 0, 1); setjmp(env) < 3; ) { body += i; if (n++ == 0) jump(); } return body == 1 && n == 1; } /* F4 for declaration */
static int d4(void) { body = 0; n = 0; caught = 0; do { body++; if (setjmp(inner)) caught++; else if (n++ == 0) jump_inner(); } while (setjmp(env)); return body == 1 && n == 1 && caught == 1; } /* D4 do, second setjmp in the body */
static int f5(void) { body = 0; n = 0; caught = 0; for (body++; setjmp(env) == 0; ) { if (setjmp(inner)) { caught++; break; } else if (n++ == 0) jump_inner(); } return body == 1 && n == 1 && caught == 1; } /* F5 for, second setjmp in the body */

int main(void) {
    if (!d1()) return 1;   /* D1 */
    if (!d2()) return 2;   /* D2 */
    if (!d3()) return 3;   /* D3 */
    if (!f1()) return 4;   /* F1 */
    if (!f2()) return 5;   /* F2 */
    if (!f3()) return 6;   /* F3 */
    if (!f4()) return 7;   /* F4 */
    if (!d4()) return 8;   /* D4 */
    if (!f5()) return 9;   /* F5 */
    return 0;
}
