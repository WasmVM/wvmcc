/* LANG-6.5.1-04 (#175) — an undeclared identifier written as the type name of
 * sizeof is not a type name, so it is parsed as an expression and rejected as
 * an undeclared identifier (6.5.1p2), where host cc reports it. */
int main(void) { return (int)sizeof(undeclared_t *) == 0; }
