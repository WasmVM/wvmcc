/* 6.7.3_restrict_non_pointer_ok.c — LANG-6.7.3-02 controls (#260, #266).
 * Verify=compile, no diagnostic. A `restrict` in the declaration specifiers
 * is valid when the type the specifiers name is a pointer to an object type,
 * whatever the declarator derives from it (an array of such pointers, ok7);
 * restrict-qualified object pointers in the declarator stay valid too. */
typedef int *IP;
int x;
restrict IP ok1;
int ok2(void) { restrict IP p = 0; return p != 0; }
int ok3(void) { int * restrict p = &x; return *p; }
void ok4(int * restrict a, char * restrict b);
struct OK5 { int * restrict m; };
void *ok6 = (int * restrict)0;
restrict IP ok7[3];
int * restrict ok8;
