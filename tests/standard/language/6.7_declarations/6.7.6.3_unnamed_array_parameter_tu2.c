/* 6.7.6.3_unnamed_array_parameter_tu2.c — the definitions for _tu1.c (#191). */
int f(int *a) { return a[0] + 1; }
int g(int (*a)[2]) { return a[1][0]; }
