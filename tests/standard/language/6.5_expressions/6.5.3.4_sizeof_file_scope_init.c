/* 6.5.3.4_sizeof_file_scope_init.c — LANG-6.5.3.4-06 (#246). Verify=run, exit 0.
 * `sizeof expr` is an integer constant expression (6.5.3.4p2, 6.6p6), so it
 * may initialize an object with static storage duration (6.7.9p4). In a
 * file-scope initializer it used to be 0, and an aggregate holding one lost
 * all its values. R1-R12 are file scope; R13-R15 are controls (block scope, a
 * function-local static, sizeof(type)), which were right before #246. The
 * values are host cc's. */
#include <stddef.h>
struct S { int a, b; };
static int x;
static int arr[] = { 1, 2, 3 };
static struct S s;
static int y = 7;
static size_t r1 = sizeof((struct S[]){ 1, 2, 3 });  /* R1: unsized struct array */
static size_t r2 = sizeof((char[]){ "abc" });        /* R2: string in braces */
static size_t r3 = sizeof((int[]){ [5] = 1 });       /* R3: designator */
static size_t r4 = sizeof((int[]){ 1, 2, 3 });       /* R4: unsized int array */
static size_t r5 = sizeof((struct S){ 1, 2 });       /* R5: struct literal */
static size_t r6 = sizeof((int){ 0 });               /* R6: scalar literal */
static size_t r7 = sizeof x;                         /* R7: identifier */
static size_t r8 = sizeof arr;                       /* R8: completed array */
static size_t r9 = sizeof s.a;                       /* R9: member */
static size_t r10 = sizeof y + 1;                    /* R10: in an expression */
static size_t r11[2] = { sizeof((int[3]){ 0 }), 1 }; /* R11: array element */
static struct S r12 = { sizeof x, 1 };               /* R12: struct member */
static size_t r15 = sizeof(int);                     /* R15: a type name */
int main(void)
{
    if (r1 != 16) return 1;
    if (r2 != 4) return 2;
    if (r3 != 24) return 3;
    if (r4 != 12) return 4;
    if (r5 != 8) return 5;
    if (r6 != 4) return 6;
    if (r7 != 4) return 7;
    if (r8 != 12) return 8;
    if (r9 != 4) return 9;
    if (r10 != 5) return 10;
    if (r11[0] != 12 || r11[1] != 1) return 11;
    if (r12.a != 4 || r12.b != 1) return 12;
    /* R13: the same forms at block scope */
    size_t b1 = sizeof((struct S[]){ 1, 2, 3 }), b2 = sizeof x;
    size_t b3 = sizeof y + 1, b4 = sizeof((int){ 0 });
    if (b1 != 16 || b2 != 4 || b3 != 5 || b4 != 4) return 13;
    /* R14: a function-local static */
    static size_t l1 = sizeof((int[]){ 1, 2, 3 }), l2 = sizeof s.a, l3 = sizeof arr;
    if (l1 != 12 || l2 != 4 || l3 != 12) return 14;
    if (r15 != 4) return 15;
    return 0;
}
