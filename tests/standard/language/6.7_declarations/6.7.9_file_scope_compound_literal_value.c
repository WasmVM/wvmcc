/* 6.7.9_file_scope_compound_literal_value.c — LANG-6.7.9-04 (#279).
 * Verify=compile-fail, one test per ROW (-DROW=n); each row is one error.
 * An object with static or thread storage duration is initialized by
 * constant expressions (6.7.9p4). A scalar compound literal used by value,
 * e.g. `(int){42}`, is the value of an object, which no constant expression
 * accesses (6.6p7-p9), also at file scope where the literal itself has static
 * storage duration (6.5.2.5p5). Before #279 these compiled and the object got
 * a wrong value (`(int){42}` gave 12). Rows: with and without `static`, a
 * floating type, an operand of `+`, a cast operand, an element of a braced
 * list, `_Thread_local`, a typedef'd type, a qualified type.
 * Controls: 6.7.9_file_scope_compound_literal_controls.c. */
typedef int I;
#if ROW == 1
static int x = (int){42};
#elif ROW == 2
int x = (int){42};
#elif ROW == 3
static double x = (double){1.5};
#elif ROW == 4
static int x = (int){42} + 1;
#elif ROW == 5
static long x = (long)(int){42};
#elif ROW == 6
static int x[2] = { (int){1}, 2 };
#elif ROW == 7
_Thread_local int x = (int){42};
#elif ROW == 8
static I x = (I){42};
#elif ROW == 9
static const int x = (const int){42};
#else
#error "select a row with -DROW=1..9"
#endif
