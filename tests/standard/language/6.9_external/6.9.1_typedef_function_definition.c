/* #324 — 6.9.1p2: the declarator of a function definition must itself give
 * the function type; a typedef of function type cannot (footnote 162). Each
 * row must be rejected with exactly one error, at the defined name.
 *   1  `static F g { … }`;  2  through a typedef of the typedef */
typedef int F(void);
#if ROW == 1
static F g { return 0; }
#elif ROW == 2
typedef F G;
G g { return 0; }
#endif
int main(void) { return 0; }
