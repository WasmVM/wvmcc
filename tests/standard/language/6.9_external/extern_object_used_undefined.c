/* LANG-6.9-02 (#220) — an `extern` object used in an expression must be
 * defined somewhere (6.9p5). Defined nowhere, the link fails with "undefined
 * reference to 'env.nodef'" (host cc's linker also rejects each row). Before
 * #220 these linked and the address silently became __heap_base's value.
 * One test per ROW (-DROW=n), linked with the default libc. */
extern int nodef;
#if ROW == 1
int main(void) { int *l = &nodef; return l ? 1 : 2; }         /* address in a function */
#elif ROW == 2
int main(void) { return nodef; }                              /* read in a function */
#elif ROW == 3
int main(void) { return (int)((long)&nodef & 255); }         /* address bits */
#elif ROW == 4
int f(void) { return nodef; }                                 /* only in a function nothing calls */
int main(void) { return 0; }
#else
#error "select a row with -DROW=1..4"
#endif
