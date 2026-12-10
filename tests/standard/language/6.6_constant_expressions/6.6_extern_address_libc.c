/* #220 — an object defined in a member of the libc archive: in wvmcc,
 * <stdio.h> defines stdout as the address of an object stdio_core.c defines
 * (&__wvmcc_stdout), so it is an address constant here and initializes a
 * static pointer. The linker pulls that member and fills in the address.
 * (Whether stdout is an address constant is the implementation's; host cc's
 * is not, so this file is wvmcc's own and has no host run.)
 * Verify=exit: 0 on success, otherwise the first failing check's number. */
#include <stdio.h>

static FILE *pout = stdout;
FILE *perr = stderr;

int main(void)
{
    static FILE *lout = stdout;        /* block-scope static */
    if (pout != stdout) return 1;
    if (perr != stderr) return 2;
    if (lout != stdout) return 3;
    return 0;
}
