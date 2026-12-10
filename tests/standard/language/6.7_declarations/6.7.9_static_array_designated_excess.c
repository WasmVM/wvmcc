/* 6.7.9_static_array_designated_excess.c — LANG-6.7.9-11 (#225).
 * Verify=compile-fail. 6.7.9p2 (Constraints): "No initializer shall attempt
 * to provide a value for an object not contained within the entity being
 * initialized." After `[1]`, the next value would be a[2] of an int[2]. Before
 * #225 this compiled with no diagnostic at file scope (2 clauses for 2
 * elements); host cc gives only a warning. */
static int a[2] = { [1] = 1, 2 };
int main(void) { return a[0]; }
