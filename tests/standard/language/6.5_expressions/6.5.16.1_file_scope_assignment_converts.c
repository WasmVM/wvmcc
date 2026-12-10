/* LANG-6.5.16.1-04 — Simple assignment to an object with static storage
 * duration converts the right operand to the object's type before storing it,
 * exactly as it does for an automatic object (ISO C17 6.5.16.1p2).
 *
 * Regression guard for #121: the codegen staged the converted value in a
 * temporary Wasm local that it typed from the *right operand* rather than from
 * the object. Whenever the two differed — `static long n; n = 3;` being the
 * shape anyone writes first — an i64 value was `local.set` into an i32 local
 * and the emitted module failed its own validation:
 *
 *     error: module validation failed in function 'f': 3: validate value type
 *     not match
 *
 * The message named the function and a byte offset, so it read as a fault in
 * whatever code touched the variable rather than in its declaration. Locals
 * (`local.tee`) and aggregate members (a store through a computed address)
 * took other paths and were never affected, which is why an array or a struct
 * holding the same `long` compiled. */

static long widened;
static int narrowed;
static double promoted;
static float demoted;
static char *nulled;
static unsigned char truncated;

int main(void)
{
    /* int RHS into a 64-bit object: the #121 repro. */
    widened = 3;
    if (widened != 3L) return 1;

    /* long RHS into a 32-bit object. */
    narrowed = 5L;
    if (narrowed != 5) return 2;

    /* Integer RHS into a floating object, and back the other way. */
    promoted = 3;
    if (promoted != 3.0) return 3;
    demoted = 3;
    if (demoted != 3.0f) return 4;
    narrowed = 3.9;             /* converted toward zero */
    if (narrowed != 3) return 5;

    /* Null pointer constant (an int) into a pointer object. */
    nulled = (char *)&truncated;
    nulled = 0;
    if (nulled != (void *)0) return 6;

    /* Store truncates modulo 256, and the value of the assignment expression
     * is the *converted* value, not the right operand. */
    truncated = 0x1234;
    if (truncated != 0x34) return 7;
    if ((widened = 7) != 7L) return 8;
    if ((narrowed = 9L) != 9) return 9;

    /* A file-scope object still reads back correctly through a later use. */
    widened = narrowed;
    if (widened != 9L) return 10;

    return 0;
}
