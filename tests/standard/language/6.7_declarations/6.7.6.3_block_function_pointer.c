/* 6.7.6.3_block_function_pointer.c — LANG-6.7.6.3 (#230). Verify=exit.
 * A declarator `T (*p)(params)` declares a pointer to function, an object
 * (6.7.6.1, 6.7.6.3), so at block scope it may have a storage-class
 * specifier and an initializer. Before #230 wvmcc took it for a function
 * declaration: R1-R4 were rejected ("function with block scope shall have no
 * explicit storage-class") and a use of R5's pointer warned "used but no
 * external definition". R6-R8 are controls that were already right. Expected
 * values are host cc's (Apple clang, -std=c17). */
static int sq(int x) { return x * x; }
static int inc(int x) { return x + 1; }
static void (*gp)(int) = 0;                           /* R8 file scope */
typedef int (*fp)(int);

int main(void) {
    static int (*r1)(int) = sq;                       /* R1 static, initialized */
    static int (*r2)(int);                            /* R2 static, zero */
    static int (*r3[2])(int) = { sq, inc };           /* R3 array of pointers */
    register int (*r4)(int) = inc;                    /* R4 register */
    int (*r5)(int) = sq;                              /* R5 automatic */
    int (*g(void))(int);                              /* R6 a function returning one */
    static fp r7 = inc;                               /* R7 through a typedef */
    if (r1(3) != 9) return 1;
    if (r2 != 0) return 2;
    if (r3[0](2) != 4 || r3[1](2) != 3) return 3;
    if (r4(4) != 5) return 4;
    if (r5(5) != 25) return 5;
    if (g()(6) != 36) return 6;
    if (r7(7) != 8) return 7;
    if (gp != 0) return 8;
    return 0;
}

int (*g(void))(int) { return sq; }
