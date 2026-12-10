/* 6.7.9_file_scope_nonconstant_accepted.c — LANG-6.7.9-04 (#265, #270).
 * Verify=compile (no error). `&*p` and `&p[i]` through a pointer object stay
 * accepted as file-scope initializers, as before (wvmcc warns that it cannot
 * encode them and zero-initializes the objects). */
int *gp;
int *q1 = &*gp;
int *q2 = &gp[1];
int main(void) { return 0; }
