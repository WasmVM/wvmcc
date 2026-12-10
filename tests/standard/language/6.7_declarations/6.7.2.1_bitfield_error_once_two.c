/* 6.7.2.1_bitfield_error_once_two.c — LANG-6.7.2.1-05 (#252).
 * Verify=compile-fail; control row: two structs with one bit-field
 * violation each, each named by two more declarations, give exactly two
 * errors, in order, at host cc's positions (the members' names). This
 * control also fails on master before #252, which reported each error once
 * per declaration naming its struct (six errors). */
struct A { int f : 40; }; struct B { int g : -1; };
struct A a1; struct B b1; struct A a2; struct B b2;
int main(void) { return 0; }
