/* #173 — a block-scope enumerator used as the first token of an expression
 * statement. The parser reads a leading identifier separately to rule out a
 * label; that path must fold the enumerator like any other use. Found in
 * review of !168: there `B == 7 ? f() : g();` and `B;` failed with "use of
 * undeclared identifier 'B'". A local that hides the enumerator is still the
 * object there. Host cc gives exit 0. */
static int hits;
static int f(void) { hits += 1; return 1; }
static int g(void) { hits += 10; return 2; }
int main(void) {
    int r = 3;
    { enum { B = 7 }; B == 7 ? f() : g(); }
    if (hits != 1) return 1;
    { enum { B = 7 }; B; r += B; }
    if (r != 10) return 2;
    { enum { C = 1 }; { int C = 4; C += 1; r += C; } }   /* the local C: 5 */
    if (r != 15) return 3;
    return 0;
}
