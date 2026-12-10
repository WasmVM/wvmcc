/* 6.7_compatible_prototype_controls.c — LANG-6.7-04 (#193), controls for
 * 6.7_conflicting_prototype.c. Verify=exit 0. Each function is declared and
 * then defined with a compatible type, so the translation unit is accepted:
 * in the comparison a parameter of array or function type is taken as the
 * adjusted pointer type and a qualified parameter as its unqualified type
 * (6.7.6.3p15); different spellings of one type and a typedef-name for it
 * name the same type; and an old-style definition after a prototype is not
 * compared parameter by parameter (#193 leaves it as it was): `char a`
 * promotes to `int`, which the prototype's `int` is compatible with. Each call
 * returns its own code if the value is wrong. */
typedef int *IP;
int h(int a[]);
int h(int *a) { return a[0]; }                       /* C1 */
int q(const int a);
int q(int a) { return a + 1; }                       /* C2a */
int r(int *const p);
int r(int *p) { return *p + 2; }                     /* C2b */
int u(int fn(void));
int u(int (*fn)(void)) { return fn() + 3; }          /* C3 */
long s(long int);
long s(long x) { return x + 4; }                     /* C4a */
unsigned w(int unsigned);
unsigned w(unsigned int x) { return x + 5; }         /* C4b */
int t(IP);
int t(int *p) { return *p + 6; }                     /* C5 */
int kr(int);
int kr(a) char a; { return a + 7; }                  /* C6 */
static int one(void) { return 1; }
int main(void) {
    int v = 10;
    if (h(&v) != 10) return 1;
    if (q(v) != 11) return 2;
    if (r(&v) != 12) return 3;
    if (u(one) != 4) return 4;
    if (s(10) != 14) return 5;
    if (w(10u) != 15u) return 6;
    if (t(&v) != 16) return 7;
    if (kr(10) != 17) return 8;
    return 0;
}
