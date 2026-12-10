/* 6.8.5.3_for_step_void.c — LANG-6.8.5.3-04 (#189). Verify=exit.
 * 6.8.5.3p1: expression-3 of a for statement is evaluated as a void
 * expression after each execution of the loop body. Its value, if it has
 * one, is discarded; a step that has void type has none. R1-R3 failed
 * before #189; R4-R5 already worked and guard that a non-void step's value
 * is still discarded. One row per line. */
static int g;
static void inc(void) { g++; }
static int next(int v) { g += 10; return v + 1; }

int main(void) {
    int i;
    g = 0; for (i = 0; i < 3; inc()) i++;              if (g != 3 || i != 3) return 1;   /* R1 void call */
    g = 0; for (i = 0; i < 3; (void)inc()) i++;        if (g != 3 || i != 3) return 2;   /* R2 cast to void */
    g = 0; for (i = 0; i < 3; i++, inc()) ;            if (g != 3 || i != 3) return 3;   /* R3 void comma */
    g = 0; for (i = 0; i < 3; i++) g++;                if (g != 3 || i != 3) return 4;   /* R4 */
    g = 0; for (i = 0; i < 3; i = next(i)) ;           if (g != 30 || i != 3) return 5;  /* R5 */
    return 0;
}
