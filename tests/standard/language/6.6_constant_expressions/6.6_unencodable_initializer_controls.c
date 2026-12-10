/* #256 controls: initializers wvmcc encodes draw no warning and keep their
 * values: the same bit-field initialized with an integer constant, and the
 * address of an object defined later in the TU, which is encoded when the
 * initializers are retried after every definition is registered (#227).
 * Verify: no warning or error; returns 0 on success, distinct non-zero on the
 * first failed check. */

struct S { int a; int b : 4; } s = { 3, 2 };

extern int later;
int *q = &later;
int later = 5;

int main(void) {
    if (s.a != 3) return 1;
    if (s.b != 2) return 2;
    if (q != &later) return 3;
    if (*q != 5) return 4;
    return 0;
}
