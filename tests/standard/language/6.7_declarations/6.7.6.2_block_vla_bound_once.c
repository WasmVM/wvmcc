/* LANG-6.7.6.2-03, LANG-6.8-01 (#293) — 6.8p3: the size expression of a VLA
 * declarator is evaluated each time the declaration is reached, in the order
 * of execution and in declarator order, with its side effects; 6.7.6.2p5: the
 * size of an instance does not change during its lifetime, so later uses of
 * the array, and `sizeof`, do not evaluate it again. Exit code: the number of
 * the first failed check. */

static int log_[8], nlog;
static int h(int v) { log_[nlog++] = v; return v + 1; }

static int calls;
static int g(void) { return ++calls + 2; }

int main(void) {
    int x = h(1), a[h(2)], y = h(3);
    if (nlog != 3 || log_[0] != 1 || log_[1] != 2 || log_[2] != 3) return 1;
    if (x != 2 || y != 4 || sizeof a != 3 * sizeof(int)) return 2;

    int b[g()];
    b[0] = 1;
    b[2] = b[0] + 1;
    if (sizeof b != 3 * sizeof(int) || b[2] != 2 || calls != 1) return 3;

    int n = 5;
    int c[n];
    n = 100;
    if (sizeof c != 5 * sizeof(int)) return 4;

    int evals = 0;
    unsigned long total = 0;
    for (int k = 1; k <= 5; ++k) {
        int e[(++evals, k)];
        total += sizeof e;
        e[k - 1] = k;
    }
    if (evals != 5 || total != 15 * sizeof(int)) return 5;
    return 0;
}
