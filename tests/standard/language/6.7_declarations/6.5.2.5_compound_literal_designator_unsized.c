/* 6.5.2.5_compound_literal_designator_unsized.c — LANG-6.7.9-11 (#226, #232).
 * Verify=run, exit 0. An index designator in a compound literal of an array of
 * unknown size is not out of range: the size comes from the initializer
 * (6.7.9p22), here six elements, with element 5 set and the others zero. */
int main(void)
{
    int *p = (int[]){ [5] = 1 };
    if (sizeof((int[]){ [5] = 1 }) != 6 * sizeof(int)) return 1;
    return p[5] == 1 && p[0] == 0 && p[4] == 0 ? 0 : 2;
}
