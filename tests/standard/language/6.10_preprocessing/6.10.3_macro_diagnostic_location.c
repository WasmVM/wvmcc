/* #192 — a diagnostic on a token that came from a macro expansion is located
 * where the macro is used: the file being compiled and the line of the use,
 * never one file's name with another file's line and column. Verify=compile-
 * fail, one test per ROW (-DROW=n); each passes only when the diagnostic names
 * this file at the expected line:column (tests/standard/CMakeLists.txt). Rows
 * 1, 3, 4, 5 and 6 match the primary location host cc (clang) reports. */
#include "6.10.3_macro_diagnostic_location.h"
#include <setjmp.h>

#define BAD undeclared_same_file
#define CALLS_BAD_FN(a) ((a) + undeclared_fn())
#define TAKES_ARG(a) ((a) + 1)
#define INNER undeclared_inner
#define OUTER (INNER + 1)

static jmp_buf env;

int f(void)
{
    int y = 1;
#if ROW == 1
    int x = HDR_BAD;                 /* macro defined in a header */
#elif ROW == 2
    int x = setjmp(env);             /* <setjmp.h> macro, rejected by #187 */
#elif ROW == 3
    int x = BAD;                     /* macro defined in this file */
#elif ROW == 4
    int x = CALLS_BAD_FN(y);         /* function-like: token from the body */
#elif ROW == 5
    int x = TAKES_ARG(undeclared_arg); /* function-like: token from the argument */
#elif ROW == 6
    int x = OUTER;                   /* nested: OUTER expands INNER */
#else
#error "select a row with -DROW=1..6"
#endif
    return x + y;
}
