/* 6.7.2.1_member_array_controls.c — LANG-6.7.2.1-14 controls (#218).
 * Verify=run, exit 0. A flexible array member (6.7.2.1p18) and positive
 * member array sizes stay accepted, and a struct whose list holds only a
 * static_assert-declaration is not an empty struct in the syntax (6.7.2.1p1;
 * it has no named members, 6.7.2.1p8). */
struct F { int n; int a[]; };
struct G { int a[1]; char b[3]; };
struct H { _Static_assert(1, "only an assertion"); };
int main(void) { return sizeof(struct G) >= 7 && sizeof(struct F) == sizeof(int) ? 0 : 1; }
