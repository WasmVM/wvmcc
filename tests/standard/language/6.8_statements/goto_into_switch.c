/* A goto into a switch body (6.8.6.1p1). It is lowered since #275: the
 * controlling expression is not evaluated and execution starts at the label,
 * so this returns 0. (Before #275 it was rejected with "goto into a switch
 * body is not supported".) */
int main(void)
{
    int x = 1;
    goto in;
    switch (x) {
    case 1: { in: return 0; }
    }
    return 1;
}
