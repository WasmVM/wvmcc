/* 6.5.15_void_operands.c — LANG-6.5.15-07 (#174 a). Verify=exit.
 * An expression of void type yields no value:
 * - 6.5.15p3, p5: the second and third operands of ?: may both be void, and
 *   the result is then void;
 * - 6.5.4p2 / 6.3.2.2: a cast to void discards its operand's value;
 * - 6.5.17p2: a comma expression has the type of its right operand.
 * Rows R1-R6 failed module validation before #174 (a); R7-R9 already
 * compiled and guard against a regression. R5 and R10 start with an
 * identifier; R10, the bare statement `c ? inc() : add(10);`, also needs
 * #185 (statement-start precedence) and was added with it (PM ruling). */
static int g;
static void inc(void) { g++; }
static void add(int n) { g += n; }

int main(void) {
    int c = 1;
    g = 0; (void)inc();                     if (g != 1) return 1;   /* R1 */
    g = 0; (c) ? inc() : add(10);           if (g != 1) return 2;   /* R2 */
    g = 0; (!c) ? inc() : add(10);          if (g != 10) return 3;  /* R2 */
    g = 0; (c) ? inc() : (void)0;           if (g != 1) return 4;   /* R3 */
    g = 0; (!c) ? (void)0 : add(5);         if (g != 5) return 5;   /* R3 */
    g = 0; (void)(c ? inc() : (void)0);     if (g != 1) return 6;   /* R4: #174's repro */
    g = 0; (void)((c) ? inc() : inc());     if (g != 1) return 7;   /* R4 */
    g = 0; (c) ? ((!c) ? add(100) : inc()) : add(1000); if (g != 1) return 8; /* R4: nested */
    g = 0; inc(), inc();                    if (g != 2) return 9;   /* R5 */
    g = 0; (void)(inc(), add(3));           if (g != 4) return 10;  /* R6 */
    g = 0; (void)0;                         if (g != 0) return 11;  /* R7 */
    g = 0; (c) ? (void)0 : (void)0;         if (g != 0) return 12;  /* R8 */
    g = 0; { int r = (inc(), 5); if (r != 5 || g != 1) return 13; } /* R9 */
    g = 0; c ? inc() : add(10);             if (g != 1) return 14;  /* R10 */
    g = 0; c = 0; c ? inc() : add(10); c = 1; if (g != 10) return 15; /* R10 */
    return 0;
}
