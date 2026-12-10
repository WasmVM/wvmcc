/* LANG-6.7.6.2-03 (#298) — a VLA larger than the shadow stack's current size
 * is allocated by growing mem[1] (#300): 400,000 bytes, both ends written,
 * then a call whose frame lies above it. */
static volatile int n = 100000;

static int callee(int v) {
    volatile int b[64];
    b[0] = v;
    return b[0];
}

int main(void) {
    int a[n];
    a[0] = 1;
    a[n - 1] = 2;
    if (callee(4) != 4) return 1;
    return a[0] + a[n - 1] == 3 ? 0 : 2;
}
