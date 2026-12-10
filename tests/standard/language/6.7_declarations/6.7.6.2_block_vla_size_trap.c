/* LANG-6.7.6.2-03 (#298) — a VLA whose size cannot be allocated traps
 * (`unreachable`) at its declaration instead of corrupting memory. wvmcc caps
 * a VLA at 2^60 bytes, the first offset a pointer cannot name, and checks the
 * element count against that before it multiplies. Each row must trap before
 * `return 0`; without the check, rows 1-3 run on with storage that overlaps
 * other objects.
 *   1  int[2^62 + 1]: the byte count 4n wraps to 4
 *   2  char[2^64 - 1]: rounding the byte count up to 8 wraps to 0
 *   3  char[2^64 - 8]: no wrap in the byte count, but base + bytes wraps
 *   4  char[2^40], run with --max-memory=1:16: mem[1] cannot grow that far
 *   5  (#295) int[2^32][2^32]: the product of the counts wraps; each multiply
 *      is checked
 *   6  (#295) int[2^20][2^20], 2^42 bytes, under the cap, run with
 *      --max-memory=1:16: mem[1] cannot grow that far
 *   7  (#295) int (*)[2^31][2^31]: a type that allocates nothing traps too
 *      when its size is past the cap */

static volatile long n1 = (1L << 62) + 1;
static volatile unsigned long n2 = ~0UL;
static volatile unsigned long n3 = ~0UL - 7;
static volatile unsigned long n4 = 1UL << 40;
static volatile unsigned long n5 = 1UL << 32;
static volatile unsigned long n6 = 1UL << 20;
static volatile unsigned long n7 = 1UL << 31;
static volatile int sink;

int main(void) {
#if ROW == 1
    int a[n1];
#elif ROW == 2
    char a[n2];
#elif ROW == 3
    char a[n3];
#elif ROW == 4
    char a[n4];
#elif ROW == 5
    int a[n5][n5];
#elif ROW == 6
    int a[n6][n6];
#elif ROW == 7
    int (*p)[n7][n7] = 0;
    int a[1][1];
    (void)p;
#endif
#if ROW >= 5
    a[0][0] = 1;
    sink = a[0][0];
#else
    a[0] = 1;
    sink = a[0];
#endif
    return 0;
}
