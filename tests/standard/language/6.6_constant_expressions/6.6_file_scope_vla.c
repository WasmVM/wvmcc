/* 6.6_file_scope_vla.c — LANG-6.6-09 controls (#255). Verify=compile-fail,
 * one test per ROW (-DROW=n); each row is one error. A bound or enumerator
 * value that is not an integer constant expression stays an error at file
 * scope after `sizeof expr` became one there:
 * - Rows 1-2: an array object and a typedef with a variable bound; a variably
 *   modified identifier has block or function prototype scope (6.7.6.2p2).
 * - Row 3: an enumerator value must be an integer constant expression
 *   (6.7.2.2p2); an object is not an operand 6.6p6 allows. */
int n = 4;
#if ROW == 1
char v[n];
#elif ROW == 2
typedef char VT[n];
#elif ROW == 3
enum { Z = n };
#endif
int main(void) { return 0; }
