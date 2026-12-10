/* #220 — an object whose address initializes a static pointer must be
 * defined by some input: linking this file alone fails with an undefined
 * reference, as it does for a function. */
extern int nowhere_defined;
int *p = &nowhere_defined;
int main(void) { return p == 0; }
