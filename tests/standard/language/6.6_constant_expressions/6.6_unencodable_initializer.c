/* #256: a static initializer that semantic analysis accepts but wvmcc's
 * codegen cannot encode yet. The object is zero-initialized and the compile
 * succeeds, with a warning at the initializer (Owner ruling on #256). Here a
 * floating constant initializes a bit-field (6.6p8, 6.7.9p11): a valid C17
 * initializer whose bit-field value wvmcc does not fold yet.
 * Verify: the warning's text and line:col, exactly one warning, exit 0, and
 * the whole object reads zero. */

struct S { int a; int b : 4; } s = { 3, 2.5 };

int main(void) {
    if (s.a != 0) return 1;
    if (s.b != 0) return 2;
    return 0;
}
