/* #220 — the definitions used by 6.6_extern_address_tu1.c. */
struct S { int a; long m; };
int ev = 5;
int arr[4] = { 10, 11, 12, 13 };
struct S sv = { 1, 42 };
int *get_ev(void) { return &ev; }
int *get_arr(int i) { return &arr[i]; }
long *get_svm(void) { return &sv.m; }
