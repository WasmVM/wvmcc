/* 6.2.1_block_extern_not_visible_after.c — LANG-6.2.1-03 (#274).
 * Verify=compile-fail. An identifier a block-scope extern declaration
 * declares is not visible after its block ends (6.2.1p4), so `ea` in g is
 * undeclared even though f declared it and it is defined later (6.5.1p2).
 * Host cc: "use of undeclared identifier 'ea'". */
void f(void) { extern int ea[3]; (void)ea; }
int g(void) { return *(ea + 1); }
int ea[3] = {10, 20, 30};
int main(void) { return g(); }
