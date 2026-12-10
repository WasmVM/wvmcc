/* 6.6_thread_local_address_constant_controls.c — LANG-6.6-06 (#265).
 * Verify=exit. Controls for 6.6_thread_local_address_constant.c: the same
 * forms on objects of static storage duration are address constants (6.6p9). */
struct T { int a; int b; int arr[2]; };
static int st;
int ga[4];
struct T gs;
int *c1 = &st;
int *c2 = &gs.b;
int *c3 = &ga[1];
int *c4 = ga;
int *c5 = ga + 1;
char *c6 = (char *)&st;
int main(void) {
    if (c1 != &st || c2 != &gs.b || c3 != &ga[1]) return 1;
    if (c4 != &ga[0] || c5 != &ga[1] || c6 != (char *)&st) return 2;
    return 0;
}
