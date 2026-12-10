/* 6.5.2.5_compound_literal_typedef_incdec.c — LANG-6.5.2.5-01 (#257).
 * Verify=run, exit 0. A compound literal whose type name is a typedef-name
 * has the typedef's type also as the operand of prefix ++/-- (6.5.2.5p3,
 * 6.5.3.1): a member or element of a typedef'd struct, union, array, nested
 * struct, typedef of a typedef, and an element through a typedef'd pointer.
 * Each row returns its own code; the expected values are host cc's. Before
 * #257 rows 1-2 and 5-7 did not compile ("left operand of '.' must be
 * struct or union type") and rows 3, 4 and 8 gave wrong values; rows 9-14
 * are controls. R6's member is a struct type without a typedef: a member
 * whose type is a typedef'd struct is #262. */
typedef struct { int a, b; } S;
typedef union { int i; double d; } U;
typedef int A3[3];
struct I2 { int a, b; };
typedef struct { struct I2 in; int z; } S4;
typedef S S_;
typedef int *IP;
typedef int I;
typedef double D;
struct T { int a, b; };
int x = 7;

int main(void) {
    if (++(S){ 1, 2 }.a != 2) return 1;                 /* R1 struct member */
    if (--(S){ 1, 2 }.b != 1) return 2;                 /* R2 struct member, -- */
    if (++(A3){ 1, 2, 3 }[1] != 3) return 3;            /* R3 array element */
    if (--(A3){ 1, 2, 3 }[2] != 2) return 4;            /* R4 array element, -- */
    if (++(U){ .i = 4 }.i != 5) return 5;               /* R5 union member */
    if (++(S4){ { 1, 2 }, 3 }.in.b != 3) return 6;      /* R6 nested member */
    if (++(S_){ 1, 2 }.a != 2) return 7;                /* R7 typedef of a typedef */
    if (++(IP){ &x }[0] != 8 || x != 8) return 8;       /* R8 element through a typedef'd pointer */
    if (++(I){ 5 } != 6) return 9;                      /* R9 typedef'd scalar */
    if ((int)(--(D){ 2.5 } * 10) != 15) return 10;      /* R10 typedef'd double */
    if ((S){ 1, 2 }.a + 1 != 2) return 11;              /* R11 not under ++ */
    if ((A3){ 1, 2, 3 }[1] + 1 != 3) return 12;         /* R12 not under ++ */
    if (++(struct T){ 1, 2 }.a != 2) return 13;         /* R13 not a typedef */
    if ((S){ 1, 2 }.a++ != 1) return 14;                /* R14 postfix ++ */
    return 0;
}
