/* #335 — 6.4.4.3p2, 6.5.3.4p2: an enumeration constant has type int, so
 * `sizeof` of one is sizeof(int). wvmcc failed in codegen with "cannot
 * determine operand type of sizeof".
 * Verify=exit: returns 0 on success, non-zero on a failed check. */

enum { EA = 1 };

unsigned long f(void) { return sizeof(EA); }

int main(void) {
    if (f() != sizeof(int)) return 1;
    return 0;
}
