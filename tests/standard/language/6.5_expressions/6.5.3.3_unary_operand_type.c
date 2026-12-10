/* LANG-6.5.3.3-05 (#211) — 6.5.3.3p1: the operand of unary + and - shall have
 * arithmetic type, of ~ integer type, of ! scalar type. One test per ROW
 * (-DROW=n); each passes only on the diagnostic at the operator, where host
 * cc reports it (tests/standard/CMakeLists.txt). */
struct S { int a; };
union U { int a; float f; };
int *p; struct S s; union U u; double d;
int f(void) {
#if ROW == 1
    return -p != 0;
#elif ROW == 2
    return +p != 0;
#elif ROW == 3
    return (-s).a;
#elif ROW == 4
    return (+s).a;
#elif ROW == 5
    return (-u).a;
#elif ROW == 6
    return (+u).a;
#elif ROW == 7
    return ~p != 0;
#elif ROW == 8
    return (~s).a;
#elif ROW == 9
    return (~u).a;
#elif ROW == 10
    return (int)~d;
#elif ROW == 11
    return !s;
#elif ROW == 12
    return !u;
#else
#error "select a row with -DROW=1..12"
#endif
}
