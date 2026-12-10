/* LANG-6.7.6.2-03 (#294) — the linker sizes the shadow stack from each
 * function's prologue; a VLA's stack-pointer adjustment must not change that.
 * A function holds a 200000-byte object, larger than the default stack
 * reserve, and a VLA. If its prologue were no longer recognised, the stack
 * would be the reserve alone and writing the object would trap. Exit code: the
 * number of the first failed check. */

static int big(int n) {
    char buf[200000];
    char v[n];
    buf[0] = 1;
    buf[199999] = 2;
    v[0] = 3;
    v[n - 1] = 4;
    if (buf[0] != 1 || buf[199999] != 2) return 1;
    if (v[0] != 3 || v[n - 1] != 4) return 2;
    return 0;
}

int main(void) { return big(1000); }
