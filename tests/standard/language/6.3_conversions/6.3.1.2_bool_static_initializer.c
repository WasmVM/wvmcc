/*
 * 6.3.1.2p1: converting a scalar to _Bool gives 0 if it compares equal to
 * 0, otherwise 1. #243: a static or file-scope _Bool initialized at compile
 * time kept the integer's low byte (2 stayed 2, 0x100000000 became 0), and
 * an address constant stored the low byte of the address (a function's
 * became 0). The address of an object or a function never compares equal
 * to a null pointer (6.5.9p6), so it converts to 1.
 *
 * Every object is read through `(int)`, so its stored value itself is
 * checked (2 would read back 2). Floating initializers, 0, 1, a cast, null
 * pointers and a bit-field are controls.
 *
 * Linked with 6.3.1.2_bool_static_initializer_defs.c, which defines the
 * ext_* objects: an object another translation unit defines also converts
 * to 1 (before this change such an initializer did not link: "reloc.DATASYM
 * site ... is outside its data segment").
 */

int obj;
int arr[4];
void fn(void) {}
enum { TWO = 2 };
struct S { _Bool b; int x; };
struct BF { _Bool b : 1; };

/* file scope: integer constants */
_Bool f1 = 2, f2 = -1, f3 = 0x100000000LL, f4 = 0x8000000000000000ULL,
      f5 = 256, f6 = 'a', f7 = sizeof(int), f8 = TWO, f9 = 1 ? 2 : 3;
/* file scope: address constants */
_Bool fa1 = &obj, fa2 = arr, fa3 = &arr[1], fa4 = fn, fa5 = "s",
      fa6 = &fn, fa7 = arr + 2;
/* an object in another linear memory (wvmcc_memidx; host cc ignores the
   attribute with a warning) */
int __attribute__((wvmcc_memidx(2))) m2obj;
_Bool fa8 = &m2obj;
/* objects another translation unit defines */
extern int ext_obj;
extern int ext_arr[];
extern void ext_fn(void);
_Bool fe1 = &ext_obj, fe2 = ext_arr, fe3 = &ext_arr[1], fe4 = ext_fn;
/* aggregates */
struct S fs = { 2, 7 };
_Bool farr[4] = { 2, 0x100000000LL, &obj, 0 };
/* an unsigned int value that wraps to 0 converts to 0 (needs #244: before
   it the 64-bit value 0x100000000 was used) */
_Bool fw = 4294967295u + 1u;
/* controls */
_Bool c1 = 0, c2 = 1, c3 = (_Bool)2, c4 = 0.5, c5 = 1e-300, c6 = -0.0,
      c7 = (void *)0, c8 = 0 ? &obj : 0;
struct BF cbf = { 2 };

#define EXPECT(n, v, want) do { if ((int)(v) != (want)) return (n); } while (0)

int main(void) {
    EXPECT(1, f1, 1); EXPECT(2, f2, 1); EXPECT(3, f3, 1); EXPECT(4, f4, 1);
    EXPECT(5, f5, 1); EXPECT(6, f6, 1); EXPECT(7, f7, 1); EXPECT(8, f8, 1);
    EXPECT(9, f9, 1); EXPECT(10, fw, 0);
    EXPECT(11, fa1, 1); EXPECT(12, fa2, 1); EXPECT(13, fa3, 1); EXPECT(14, fa4, 1);
    EXPECT(15, fa5, 1); EXPECT(16, fa6, 1); EXPECT(17, fa7, 1); EXPECT(18, fa8, 1);
    EXPECT(19, fe1, 1); EXPECT(20, fe2, 1);
    EXPECT(27, fe3, 1); EXPECT(28, fe4, 1);
    EXPECT(21, fs.b, 1); EXPECT(22, fs.x, 7);
    EXPECT(23, farr[0], 1); EXPECT(24, farr[1], 1); EXPECT(25, farr[2], 1);
    EXPECT(26, farr[3], 0);

    /* block scope statics */
    static _Bool s1 = 2, s2 = 0x100000000LL, s3 = &obj, s4 = fn, s5 = -1,
                 s6 = &ext_obj, s7 = 4294967295u + 1u;
    static struct S ss = { 0x100000000LL, 9 };
    EXPECT(31, s1, 1); EXPECT(32, s2, 1); EXPECT(33, s3, 1); EXPECT(34, s4, 1);
    EXPECT(35, s5, 1); EXPECT(38, s6, 1); EXPECT(39, s7, 0); EXPECT(36, ss.b, 1); EXPECT(37, ss.x, 9);

    /* controls */
    EXPECT(41, c1, 0); EXPECT(42, c2, 1); EXPECT(43, c3, 1); EXPECT(44, c4, 1);
    EXPECT(45, c5, 1); EXPECT(46, c6, 0); EXPECT(47, c7, 0); EXPECT(48, c8, 0);
    EXPECT(49, cbf.b, 1);
    static _Bool sc1 = 0.5, sc2 = 0, sc3 = 1;
    EXPECT(51, sc1, 1); EXPECT(52, sc2, 0); EXPECT(53, sc3, 1);
    return 0;
}
