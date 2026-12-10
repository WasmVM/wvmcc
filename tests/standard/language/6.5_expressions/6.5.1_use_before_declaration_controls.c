/* LANG-6.5.1-04 (#221) — controls: uses after the declaration stay
 * accepted, including a name used in its own initializer (its scope begins
 * after its declarator, 6.2.1p7), a block-scope extern declaration, an
 * enumeration constant used later in the same enumerator list, recursion,
 * and a call after a prototype whose definition comes later. Verify=exit. */
int v = 5;
static int *q = &v;
int *self = (int *)&self;
enum { A = 2, B = A + 1 };
int h(void);
int f(void) { return h(); }
int h(void) { return 4; }
static int fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }
int x;
static int setx(void) { extern int x; x = 9; return x; }
int main(void) {
    if (q != &v || *q != 5) return 1;
    if (self != (int *)&self) return 2;
    if (B != 3) return 3;
    if (f() != 4) return 4;
    if (fact(4) != 24) return 5;
    if (setx() != 9 || x != 9) return 6;
    return 0;
}
