/*
 * 6.7.9p11: a scalar is initialized as by simple assignment, with the
 * conversion to the object's type. #231: a block-scope static whose
 * initializer wvmcc does not encode at compile time is initialized once
 * at run time, and that store must convert the value as well.
 *
 * Every initializer below is a conditional expression: wvmcc's
 * compile-time encoders have no case for `?:` with these operand types,
 * so each object takes the run-time path (measured: each function keeps
 * a guard global). The first group's value has a type other than the
 * object's; the second group's already has the object's type (controls).
 *
 * Each object is checked for its value, then changed through its address;
 * a second call must see the change, not a second initialization.
 * Expected values are written as constants; host cc gives the same.
 */

typedef void (*fp)(int);
void f(int a) { (void)a; }
void g(int a) { (void)a; }
int gv;

#define ROW(fn, T, INIT) static T *fn(void) { static T x = INIT; return &x; }

/* the value's type differs from the object's */
ROW(r1, double, 1 ? 2 : 3)                    /* int -> double */
ROW(r2, double, 1 ? -1 : 2)                   /* int -> double, negative */
ROW(r3, double, 1 ? 4000000000u : 2)          /* unsigned int -> double */
ROW(r4, float, 1 ? 0.5 : 1.0)                 /* double -> float */
ROW(r5, float, 1 == 1)                        /* int -> float */
ROW(r6, float, 1 ? 2LL : 3)                   /* long long -> float */
ROW(r7, double, 1 ? (float)0.1 : 0)           /* float -> double */
ROW(r8, short, 1 ? 7000.5 : 0)                /* double -> short */
ROW(r9, char, 1 ? 'a' + 0.5 : 0)              /* double -> char */
ROW(r10, unsigned, 1 ? 4000000000.0 : 0)      /* double -> unsigned int */
ROW(r11, long, 1 ? 5000000000.0 : 3)          /* double -> long */
ROW(r12, fp, 1 ? (fp)-1 : (fp)0)              /* integer cast to a function pointer */
ROW(r13, _Bool, 1 ? 2.5 : 0)                  /* double -> _Bool (6.3.1.2p1: 1) */
ROW(r14, _Bool, 1 ? 0.5 : 0)                  /* double -> _Bool: 1, not truncated */
ROW(r15, _Bool, 1 ? 0.0 : 1)                  /* double -> _Bool: 0 */

/* controls: the value already has the object's type */
ROW(c1, fp, 1 ? f : g)
ROW(c2, int *, 1 ? &gv : 0)
ROW(c3, double, (double)(1 ? 2 : 3))
ROW(c4, int, (int)(1 ? 2.5 : 0))

#define CHECK(n, fn, T, EXPECT)                                  \
    do {                                                         \
        T *p = fn();                                             \
        if (!(*p == (EXPECT))) return (n);                       \
        *p = (T)0;                                               \
        if (fn() != p || !(*fn() == (T)0)) return 100 + (n);     \
    } while (0)

int main(void) {
    CHECK(1, r1, double, 2.0);
    CHECK(2, r2, double, -1.0);
    CHECK(3, r3, double, 4000000000.0);
    CHECK(4, r4, float, 0.5f);
    CHECK(5, r5, float, 1.0f);
    CHECK(6, r6, float, 2.0f);
    CHECK(7, r7, double, 0.100000001490116119384765625);
    CHECK(8, r8, short, 7000);
    CHECK(9, r9, char, 97);
    CHECK(10, r10, unsigned, 4000000000u);
    CHECK(11, r11, long, 5000000000L);
    CHECK(12, r12, fp, (fp)-1);
    CHECK(13, r13, _Bool, 1);
    CHECK(14, r14, _Bool, 1);
    CHECK(15, r15, _Bool, 0);

    CHECK(31, c1, fp, f);
    CHECK(32, c2, int *, &gv);
    CHECK(33, c3, double, 2.0);
    CHECK(34, c4, int, 2);
    return 0;
}
