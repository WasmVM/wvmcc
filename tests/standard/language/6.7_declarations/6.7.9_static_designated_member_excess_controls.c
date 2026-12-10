/* 6.7.9_static_designated_member_excess_controls.c — LANG-6.7.9-11 (#242).
 * Verify=exit. Controls for 6.7.9_static_designated_member_excess.c:
 * file-scope initializers whose braced list for a designated member fills it
 * exactly or partly, with designators, brace elision or a string literal,
 * stay accepted and give the same values as host cc. R24-R31 are members of
 * a typedef-named type and a const member; R24, R27, R30 and R31 were
 * rejected as "too many initializers for scalar" before #242. */
struct In { int x, y; };
struct Out { struct In in; };
union U { int a; float b; };
struct OU { union U u; int z; };
struct OA { int a[2]; int z; };
struct Deep { struct Out o; };
struct OS { struct In arr[2]; };
struct C { char s[4]; };
struct A { int a; struct { struct In q; }; };
struct In3 { int x, y, z; };
struct O3 { struct In3 in; };
typedef struct In In_t;
typedef int A2[2];
struct TIn { In_t in; };
struct TA { A2 a; };
struct CIn { const struct In in; };
union UT { In_t in; int z; };
struct W { union UT u; };

static struct Out r1 = { .in = { 1, 2 } };
static struct Out r2 = { .in = { .y = 2 } };
static struct Deep r3 = { .o.in = { 1, 2 } };
static struct Deep r4 = { .o = { .in = { 1, 2 } } };
static struct OA r5 = { .a = { 1, 2 }, 3 };
static struct OA r6 = { .a = { [1] = 2 } };
static struct OA r7 = { .a = { [0] = 1, 2 } };
static struct OU r8 = { .u = { 1 }, 2 };
static struct OU r9 = { .u = { .b = 1.5f } };
static struct OU r10 = { .u = { .a = 1, .b = 2.0f } };       /* the last clause decides */
static struct OS r11 = { .arr = { { 1, 2 }, { 3, 4 } } };
static struct OS r12 = { .arr = { 1, 2, 3, 4 } };            /* brace elision inside */
static struct OS r13 = { .arr[1] = { 3, 4 } };
static struct OS r14 = { .arr = { [1] = { 3, 4 } } };
static struct Out r15 = { .in = { 1 } };
static struct C r16 = { .s = "abc" };
static struct A r17 = { .q = { 1, 2 } };                     /* member of an anonymous member */
static struct A r18 = { 1, 2, 3 };
static struct O3 r19 = { .in = { .y = 2, 3 } };
static struct Out r20 = { .in = { .x = 1, 2 } };
static struct OU r21 = { .u = { .b = 1.0f, .a = 7 } };
struct Out r22 = { .in = { 4, 5 } };                         /* external linkage */
static int r23[2][2] = { [1] = { 5, 6 } };
static struct TIn r24 = { { 1, 2 } };
static struct TIn r25 = { .in = { 1, 2 } };
static struct TA r26 = { .a = { 1, 2 } };
static struct TA r27 = { { 1, 2 } };
static struct CIn r28 = { .in = { 1, 2 } };
static struct W r29 = { .u = { .in = { 1, 2 } } };
static struct W r30 = { { { 1, 2 } } };
static union UT r31 = { .in = { 1, 2 } };

int main(void) {
    if (r1.in.x != 1 || r1.in.y != 2) return 1;
    if (r2.in.x != 0 || r2.in.y != 2) return 2;
    if (r3.o.in.x != 1 || r3.o.in.y != 2) return 3;
    if (r4.o.in.x != 1 || r4.o.in.y != 2) return 4;
    if (r5.a[0] != 1 || r5.a[1] != 2 || r5.z != 3) return 5;
    if (r6.a[0] != 0 || r6.a[1] != 2) return 6;
    if (r7.a[0] != 1 || r7.a[1] != 2) return 7;
    if (r8.u.a != 1 || r8.z != 2) return 8;
    if (r9.u.b != 1.5f) return 9;
    if (r10.u.b != 2.0f) return 10;
    if (r11.arr[1].x != 3 || r11.arr[1].y != 4) return 11;
    if (r12.arr[0].y != 2 || r12.arr[1].x != 3 || r12.arr[1].y != 4) return 12;
    if (r13.arr[0].x != 0 || r13.arr[1].y != 4) return 13;
    if (r14.arr[0].x != 0 || r14.arr[1].x != 3) return 14;
    if (r15.in.x != 1 || r15.in.y != 0) return 15;
    if (r16.s[0] != 'a' || r16.s[3] != 0) return 16;
    if (r17.q.x != 1 || r17.q.y != 2) return 17;
    if (r18.a != 1 || r18.q.x != 2 || r18.q.y != 3) return 18;
    if (r19.in.x != 0 || r19.in.y != 2 || r19.in.z != 3) return 19;
    if (r20.in.x != 1 || r20.in.y != 2) return 20;
    if (r21.u.a != 7) return 21;
    if (r22.in.x != 4 || r22.in.y != 5) return 22;
    if (r23[0][0] != 0 || r23[1][0] != 5 || r23[1][1] != 6) return 23;
    if (r24.in.x != 1 || r24.in.y != 2) return 24;
    if (r25.in.x != 1 || r25.in.y != 2) return 25;
    if (r26.a[0] != 1 || r26.a[1] != 2) return 26;
    if (r27.a[0] != 1 || r27.a[1] != 2) return 27;
    if (r28.in.x != 1 || r28.in.y != 2) return 28;
    if (r29.u.in.x != 1 || r29.u.in.y != 2) return 29;
    if (r30.u.in.x != 1 || r30.u.in.y != 2) return 30;
    if (r31.in.x != 1 || r31.in.y != 2) return 31;
    return 0;
}
