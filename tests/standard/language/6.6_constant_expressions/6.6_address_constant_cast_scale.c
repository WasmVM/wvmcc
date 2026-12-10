/*
 * 6.5.6p8: in pointer + integer, the integer is scaled by the size of the
 * pointer operand's pointed-to type. In an address constant `(T *)obj + n`
 * that operand is the cast, so the offset is n * sizeof(T) (6.6p9 allows a
 * cast in an address constant). #250: wvmcc scaled by the object's own
 * element type (`(char *)arr + 4` moved 16 bytes for an int array).
 *
 * Each pointer's byte offset from its object is compared with a constant;
 * host cc gives the same. Linked with 6.6_address_constant_cast_scale_defs.c,
 * which defines the ext_* objects (their addresses are filled in at link
 * time, reloc.DATASYM). Controls: &arr[k], arr + k, a cast with no
 * arithmetic, and a cast back to int *. A cast to a typedef'd pointer type
 * is #253 and is not tested here.
 */

struct S { int a; int b; };
int arr[4] = {1, 2, 3, 4};
struct S sarr[3];
int obj;
extern int ext_arr[];
extern int ext_obj;
extern struct S ext_s[];

char *p1 = (char *)arr + 4;
short *p2 = (short *)arr + 2;
char *p3 = (char *)arr + 8 - 4;
char *p4 = (char *)&obj + 2;
struct S *p5 = (struct S *)arr + 1;
char *p6 = (char *)sarr + 8;
char *p7 = (char *)&arr[3] - 4;
short *p8 = (short *)&arr[2] - 1;
char *p9 = 4 + (char *)arr;
/* objects another translation unit defines */
char *e1 = (char *)ext_arr + 4;
short *e2 = (short *)&ext_obj + 1;
char *e3 = (char *)ext_s + 8;
/* controls */
char *c1 = (char *)&arr[1];
int *c2 = arr + 1;
int *c3 = &arr[2];
int *c4 = (int *)(char *)arr + 1;

#define OFF(p, base) ((long)((char *)(p) - (char *)(base)))
#define EXPECT(n, v, want) do { if ((v) != (want)) return (n); } while (0)

int main(void) {
    static char *b1 = (char *)arr + 4;
    static short *b2 = (short *)&arr[2] - 1;
    static char *b3 = (char *)ext_arr + 4;

    EXPECT(1, OFF(p1, arr), 4);
    EXPECT(2, OFF(p2, arr), 4);
    EXPECT(3, OFF(p3, arr), 4);
    EXPECT(4, OFF(p4, &obj), 2);
    EXPECT(5, OFF(p5, arr), 8);
    EXPECT(6, OFF(p6, sarr), 8);
    EXPECT(7, OFF(p7, arr), 8);
    EXPECT(8, OFF(p8, arr), 6);
    EXPECT(9, OFF(p9, arr), 4);
    EXPECT(11, OFF(e1, ext_arr), 4);
    EXPECT(12, OFF(e2, &ext_obj), 2);
    EXPECT(13, OFF(e3, ext_s), 8);
    EXPECT(21, OFF(b1, arr), 4);
    EXPECT(22, OFF(b2, arr), 6);
    EXPECT(23, OFF(b3, ext_arr), 4);
    EXPECT(31, OFF(c1, arr), 4);
    EXPECT(32, OFF(c2, arr), 4);
    EXPECT(33, OFF(c3, arr), 8);
    EXPECT(34, OFF(c4, arr), 4);
    /* the values read through them */
    EXPECT(41, *(int *)p1, 2);
    EXPECT(42, *(int *)p7, 3);
    return 0;
}
