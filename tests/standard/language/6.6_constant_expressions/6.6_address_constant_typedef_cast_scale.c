/*
 * 6.5.6p8: in pointer + integer, the integer is scaled by the size of the
 * pointer operand's pointed-to type. When that operand is a cast to a
 * typedef name for a pointer type, `(T)obj + n`, the pointed-to type is T's
 * referenced type (6.7.8p3: a typedef name is a synonym for its type).
 * #253: wvmcc lost the typedef name in the cast, so the offset was scaled by
 * the object's own element type in an address constant (6.6p9) and was not
 * scaled at all at run time.
 *
 * Each pointer's byte offset from its object is compared with a constant;
 * host cc gives the same. Rows: file-scope and block-scope static address
 * constants and run-time expressions, for typedefs of char *, int *, a
 * typedef of a typedef, const short * and struct S *, with + and -.
 * Controls: the same casts spelled without a typedef (#250), and a cast to a
 * typedef of void * (whose value is then cast to char * before the
 * arithmetic, since arithmetic on void * is not C, 6.5.6p2).
 *
 * The last rows put a pointer into another linear memory (wvmcc_memidx; host
 * cc ignores the attribute) through a typedef'd pointer cast: the pointer
 * keeps its value, so the write reaches the object.
 */

typedef char *cp;
typedef int *ip;
typedef ip ip2;
typedef const short *sp;
struct S { int a; int b; };
typedef struct S *Sp;
typedef void *vp;

int arr[4] = {1, 2, 3, 4};
char cbuf[64];

/* file scope */
char *s1 = (cp)arr + 4;
int *s2 = (ip)cbuf + 1;
int *s3 = (ip2)cbuf + 2;
const short *s4 = (sp)cbuf + 3;
struct S *s5 = (Sp)cbuf + 1;
int *s6 = (ip)&cbuf[16] - 1;
const short *s7 = (sp)&cbuf[16] - 2;
/* controls */
int *c1 = (int *)cbuf + 1;
char *c2 = (char *)arr + 4;
char *c3 = (char *)(vp)arr + 4;

int __attribute__((wvmcc_memidx(2))) m2[2];

#define OFF(p, base) ((long)((char *)(p) - (char *)(base)))
#define EXPECT(n, v, want) do { if ((v) != (want)) return (n); } while (0)

int main(void) {
    static int *b1 = (ip)cbuf + 1;
    static const short *b2 = (sp)&cbuf[16] - 2;
    static char *b3 = (cp)arr + 4;
    char *b = cbuf;

    EXPECT(1, OFF(s1, arr), 4);
    EXPECT(2, OFF(s2, cbuf), 4);
    EXPECT(3, OFF(s3, cbuf), 8);
    EXPECT(4, OFF(s4, cbuf), 6);
    EXPECT(5, OFF(s5, cbuf), 8);
    EXPECT(6, OFF(s6, cbuf), 12);
    EXPECT(7, OFF(s7, cbuf), 12);
    EXPECT(11, OFF(b1, cbuf), 4);
    EXPECT(12, OFF(b2, cbuf), 12);
    EXPECT(13, OFF(b3, arr), 4);
    /* run time */
    EXPECT(21, OFF((cp)b + 4, cbuf), 4);
    EXPECT(22, OFF((ip)b + 1, cbuf), 4);
    EXPECT(23, OFF((ip2)b + 2, cbuf), 8);
    EXPECT(24, OFF((sp)b + 3, cbuf), 6);
    EXPECT(25, OFF((Sp)b + 1, cbuf), 8);
    EXPECT(26, OFF((ip)(b + 16) - 1, cbuf), 12);
    EXPECT(27, OFF((sp)(b + 16) - 2, cbuf), 12);
    /* controls */
    EXPECT(31, OFF(c1, cbuf), 4);
    EXPECT(32, OFF(c2, arr), 4);
    EXPECT(33, OFF(c3, arr), 4);
    EXPECT(34, OFF((int *)b + 1, cbuf), 4);
    EXPECT(35, OFF((char *)(vp)b + 4, cbuf), 4);
    /* a pointer into memory 2, through a typedef'd pointer cast */
    {
        int *a = m2;
        int *x = (vp)a;
        int *y = (ip)a;
        EXPECT(41, x == a, 1);
        EXPECT(42, y == a, 1);
        *x = 5;
        EXPECT(43, m2[0], 5);
        *((ip)a + 1) = 7;
        EXPECT(44, m2[1], 7);
    }
    return 0;
}
