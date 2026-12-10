/* LANG-6.5.1.1-03 — the controlling expression of a generic selection is not
 * evaluated (C17 6.5.1.1p3): its side effects, a call, and a pointer
 * increment must not happen. Each check returns its own code. Verify=exit. */
static int calls;
static int f(void) { calls++; return 0; }

int main(void) {
    int i = 0;
    int r = _Generic(i++, int: 5, default: 6);
    int s = _Generic(f(), int: 7, default: 8);
    int arr[2] = { 0, 0 };
    int *p = arr;
    int t = _Generic(*p++, int: 9, default: 10);
    if (i != 0) return 1;
    if (calls != 0) return 2;
    if (p != arr) return 3;
    if (r != 5 || s != 7 || t != 9) return 4;
    (void)i++;                      /* control: the same expression, evaluated */
    if (i != 1) return 5;
    return 0;
}
