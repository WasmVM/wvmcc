/* 6.7.2.1_anonymous_member_init_elision.c — LANG-6.7.2.1-09 (#197). Verify=exit.
 * An anonymous struct or union member is one member in declaration order
 * (6.7.2.1p13), so brace elision (6.7.9p20) fills it like any other
 * subaggregate, and values after a designator for a member inside it continue
 * inside it and then outward (6.7.9p17). Each row Rn is checked at file scope,
 * as a block-scope static and as a block-scope automatic object; the first
 * failed check returns 3*(n-1)+1, +2 or +3 respectively. The expected values
 * were taken from host cc (Apple clang, -std=c17) running the same
 * declarations. R11 and R13 have no file-scope form: there the value after the
 * designated member is still rejected (#194). */
struct In { int x, y; };
struct E { int a; struct { int p, q; }; int z; };
struct F { struct { int p, q; }; int z; };
struct G { int a; int z; union { int u; long w; }; };
struct H { int a; struct { int p; struct { int r, s; }; }; int z; };
union V { struct { int p, q; }; long l; };
struct O { struct E e; int k; };
struct P { struct In in; struct { int p; }; int z; };
struct B { struct { int p, q; }; struct In in; int z; };
struct C { struct In in; struct { int p, q; }; int z; };
struct D { struct In in; int z; union { int u; long w; }; };
struct Q { int a; struct { struct In in; int t; }; int z; };

static struct E f1 = { 1, 2 };  /* R1 issue a1/a2: elision into the anonymous member */
static struct E f2 = { 1, 2, 3, 4 };  /* R2 */
static struct E f3 = { .q = 7, 8 };  /* R3 value after a designator inside the anonymous member */
static struct F f4 = { 1, 2, 3 };  /* R4 anonymous member first */
static union V f5 = { 1, 2 };  /* R5 union whose first member is anonymous */
static struct O f6 = { { 1, 2 }, 5 };  /* R6 inside an enclosing struct */
static struct P f7 = { 1, 2, { 3 }, 4 };  /* R7 named aggregate member elided, then the anonymous member braced */
static struct B f8 = { .in.x = 1, 2 };  /* R8 nested designator, anonymous member first */
static struct C f9 = { .in.x = 1, 2 };  /* R9 nested designator, anonymous member in the middle */
static struct D f10 = { .in.x = 1, 2 };  /* R10 nested designator, anonymous union last */
static struct E f12 = { .p = 7, 8, 9 };  /* R12 continues inside, then past, the anonymous member */
static struct H f14 = { 1, 2, 3, 4, 5 };  /* R14 nested anonymous members */
static struct H f15 = { .s = 4, 5 };  /* R15 designator two anonymous levels down */
static struct H f16 = { .r = 3, 4, 5 };  /* R16 */
static struct E f17 = { .z = 9, .p = 1, 2 };  /* R17 */
static struct Q f18 = { 1, 2, 3, 4, 5 };  /* R18 named aggregate inside the anonymous member */
static struct Q f19 = { .in.y = 5, 6, 7 };  /* R19 */
static struct G f20 = { 1, 2, 3 };  /* R20 anonymous union last */
static struct O f21 = { 1, 2, 3, 4, 5 };  /* R21 */
static struct E f22[2] = { 1, 2, 3, 4, 5, 6, 7, 8 };  /* R22 array elements */
static struct E f23[2] = { { 1, 2, 3, 4 }, 5, 6, 7, 8 };  /* R23 */
static struct F f24[2] = { 1, 2, 3, 4, 5, 6 };  /* R24 */
static struct O f25[2] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };  /* R25 */
static union V f26[2] = { 1, 2, 3, 4 };  /* R26 */

int main(void) {
    {   /* R1 */
        static struct E s1 = { 1, 2 };
        struct E b1 = { 1, 2 };
        if (f1.a != 1 || f1.p != 2 || f1.q != 0 || f1.z != 0) return 1;
        if (s1.a != 1 || s1.p != 2 || s1.q != 0 || s1.z != 0) return 2;
        if (b1.a != 1 || b1.p != 2 || b1.q != 0 || b1.z != 0) return 3;
    }
    {   /* R2 */
        static struct E s2 = { 1, 2, 3, 4 };
        struct E b2 = { 1, 2, 3, 4 };
        if (f2.a != 1 || f2.p != 2 || f2.q != 3 || f2.z != 4) return 4;
        if (s2.a != 1 || s2.p != 2 || s2.q != 3 || s2.z != 4) return 5;
        if (b2.a != 1 || b2.p != 2 || b2.q != 3 || b2.z != 4) return 6;
    }
    {   /* R3 */
        static struct E s3 = { .q = 7, 8 };
        struct E b3 = { .q = 7, 8 };
        if (f3.a != 0 || f3.p != 0 || f3.q != 7 || f3.z != 8) return 7;
        if (s3.a != 0 || s3.p != 0 || s3.q != 7 || s3.z != 8) return 8;
        if (b3.a != 0 || b3.p != 0 || b3.q != 7 || b3.z != 8) return 9;
    }
    {   /* R4 */
        static struct F s4 = { 1, 2, 3 };
        struct F b4 = { 1, 2, 3 };
        if (f4.p != 1 || f4.q != 2 || f4.z != 3) return 10;
        if (s4.p != 1 || s4.q != 2 || s4.z != 3) return 11;
        if (b4.p != 1 || b4.q != 2 || b4.z != 3) return 12;
    }
    {   /* R5 */
        static union V s5 = { 1, 2 };
        union V b5 = { 1, 2 };
        if (f5.p != 1 || f5.q != 2) return 13;
        if (s5.p != 1 || s5.q != 2) return 14;
        if (b5.p != 1 || b5.q != 2) return 15;
    }
    {   /* R6 */
        static struct O s6 = { { 1, 2 }, 5 };
        struct O b6 = { { 1, 2 }, 5 };
        if (f6.e.a != 1 || f6.e.p != 2 || f6.e.q != 0 || f6.e.z != 0 || f6.k != 5) return 16;
        if (s6.e.a != 1 || s6.e.p != 2 || s6.e.q != 0 || s6.e.z != 0 || s6.k != 5) return 17;
        if (b6.e.a != 1 || b6.e.p != 2 || b6.e.q != 0 || b6.e.z != 0 || b6.k != 5) return 18;
    }
    {   /* R7 */
        static struct P s7 = { 1, 2, { 3 }, 4 };
        struct P b7 = { 1, 2, { 3 }, 4 };
        if (f7.in.x != 1 || f7.in.y != 2 || f7.p != 3 || f7.z != 4) return 19;
        if (s7.in.x != 1 || s7.in.y != 2 || s7.p != 3 || s7.z != 4) return 20;
        if (b7.in.x != 1 || b7.in.y != 2 || b7.p != 3 || b7.z != 4) return 21;
    }
    {   /* R8 */
        static struct B s8 = { .in.x = 1, 2 };
        struct B b8 = { .in.x = 1, 2 };
        if (f8.p != 0 || f8.q != 0 || f8.in.x != 1 || f8.in.y != 2 || f8.z != 0) return 22;
        if (s8.p != 0 || s8.q != 0 || s8.in.x != 1 || s8.in.y != 2 || s8.z != 0) return 23;
        if (b8.p != 0 || b8.q != 0 || b8.in.x != 1 || b8.in.y != 2 || b8.z != 0) return 24;
    }
    {   /* R9 */
        static struct C s9 = { .in.x = 1, 2 };
        struct C b9 = { .in.x = 1, 2 };
        if (f9.in.x != 1 || f9.in.y != 2 || f9.p != 0 || f9.q != 0 || f9.z != 0) return 25;
        if (s9.in.x != 1 || s9.in.y != 2 || s9.p != 0 || s9.q != 0 || s9.z != 0) return 26;
        if (b9.in.x != 1 || b9.in.y != 2 || b9.p != 0 || b9.q != 0 || b9.z != 0) return 27;
    }
    {   /* R10 */
        static struct D s10 = { .in.x = 1, 2 };
        struct D b10 = { .in.x = 1, 2 };
        if (f10.in.x != 1 || f10.in.y != 2 || f10.z != 0 || f10.u != 0) return 28;
        if (s10.in.x != 1 || s10.in.y != 2 || s10.z != 0 || s10.u != 0) return 29;
        if (b10.in.x != 1 || b10.in.y != 2 || b10.z != 0 || b10.u != 0) return 30;
    }
    {   /* R11 */
        static struct C s11 = { .in.x = 1, 2, 3, 4, 5 };
        struct C b11 = { .in.x = 1, 2, 3, 4, 5 };
        if (s11.in.x != 1 || s11.in.y != 2 || s11.p != 3 || s11.q != 4 || s11.z != 5) return 32;
        if (b11.in.x != 1 || b11.in.y != 2 || b11.p != 3 || b11.q != 4 || b11.z != 5) return 33;
    }
    {   /* R12 */
        static struct E s12 = { .p = 7, 8, 9 };
        struct E b12 = { .p = 7, 8, 9 };
        if (f12.a != 0 || f12.p != 7 || f12.q != 8 || f12.z != 9) return 34;
        if (s12.a != 0 || s12.p != 7 || s12.q != 8 || s12.z != 9) return 35;
        if (b12.a != 0 || b12.p != 7 || b12.q != 8 || b12.z != 9) return 36;
    }
    {   /* R13 */
        static struct E s13 = { 1, .p = 2, 3, 4 };
        struct E b13 = { 1, .p = 2, 3, 4 };
        if (s13.a != 1 || s13.p != 2 || s13.q != 3 || s13.z != 4) return 38;
        if (b13.a != 1 || b13.p != 2 || b13.q != 3 || b13.z != 4) return 39;
    }
    {   /* R14 */
        static struct H s14 = { 1, 2, 3, 4, 5 };
        struct H b14 = { 1, 2, 3, 4, 5 };
        if (f14.a != 1 || f14.p != 2 || f14.r != 3 || f14.s != 4 || f14.z != 5) return 40;
        if (s14.a != 1 || s14.p != 2 || s14.r != 3 || s14.s != 4 || s14.z != 5) return 41;
        if (b14.a != 1 || b14.p != 2 || b14.r != 3 || b14.s != 4 || b14.z != 5) return 42;
    }
    {   /* R15 */
        static struct H s15 = { .s = 4, 5 };
        struct H b15 = { .s = 4, 5 };
        if (f15.a != 0 || f15.p != 0 || f15.r != 0 || f15.s != 4 || f15.z != 5) return 43;
        if (s15.a != 0 || s15.p != 0 || s15.r != 0 || s15.s != 4 || s15.z != 5) return 44;
        if (b15.a != 0 || b15.p != 0 || b15.r != 0 || b15.s != 4 || b15.z != 5) return 45;
    }
    {   /* R16 */
        static struct H s16 = { .r = 3, 4, 5 };
        struct H b16 = { .r = 3, 4, 5 };
        if (f16.a != 0 || f16.p != 0 || f16.r != 3 || f16.s != 4 || f16.z != 5) return 46;
        if (s16.a != 0 || s16.p != 0 || s16.r != 3 || s16.s != 4 || s16.z != 5) return 47;
        if (b16.a != 0 || b16.p != 0 || b16.r != 3 || b16.s != 4 || b16.z != 5) return 48;
    }
    {   /* R17 */
        static struct E s17 = { .z = 9, .p = 1, 2 };
        struct E b17 = { .z = 9, .p = 1, 2 };
        if (f17.a != 0 || f17.p != 1 || f17.q != 2 || f17.z != 9) return 49;
        if (s17.a != 0 || s17.p != 1 || s17.q != 2 || s17.z != 9) return 50;
        if (b17.a != 0 || b17.p != 1 || b17.q != 2 || b17.z != 9) return 51;
    }
    {   /* R18 */
        static struct Q s18 = { 1, 2, 3, 4, 5 };
        struct Q b18 = { 1, 2, 3, 4, 5 };
        if (f18.a != 1 || f18.in.x != 2 || f18.in.y != 3 || f18.t != 4 || f18.z != 5) return 52;
        if (s18.a != 1 || s18.in.x != 2 || s18.in.y != 3 || s18.t != 4 || s18.z != 5) return 53;
        if (b18.a != 1 || b18.in.x != 2 || b18.in.y != 3 || b18.t != 4 || b18.z != 5) return 54;
    }
    {   /* R19 */
        static struct Q s19 = { .in.y = 5, 6, 7 };
        struct Q b19 = { .in.y = 5, 6, 7 };
        if (f19.a != 0 || f19.in.x != 0 || f19.in.y != 5 || f19.t != 6 || f19.z != 7) return 55;
        if (s19.a != 0 || s19.in.x != 0 || s19.in.y != 5 || s19.t != 6 || s19.z != 7) return 56;
        if (b19.a != 0 || b19.in.x != 0 || b19.in.y != 5 || b19.t != 6 || b19.z != 7) return 57;
    }
    {   /* R20 */
        static struct G s20 = { 1, 2, 3 };
        struct G b20 = { 1, 2, 3 };
        if (f20.a != 1 || f20.z != 2 || f20.u != 3) return 58;
        if (s20.a != 1 || s20.z != 2 || s20.u != 3) return 59;
        if (b20.a != 1 || b20.z != 2 || b20.u != 3) return 60;
    }
    {   /* R21 */
        static struct O s21 = { 1, 2, 3, 4, 5 };
        struct O b21 = { 1, 2, 3, 4, 5 };
        if (f21.e.a != 1 || f21.e.p != 2 || f21.e.q != 3 || f21.e.z != 4 || f21.k != 5) return 61;
        if (s21.e.a != 1 || s21.e.p != 2 || s21.e.q != 3 || s21.e.z != 4 || s21.k != 5) return 62;
        if (b21.e.a != 1 || b21.e.p != 2 || b21.e.q != 3 || b21.e.z != 4 || b21.k != 5) return 63;
    }
    {   /* R22 */
        static struct E s22[2] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        struct E b22[2] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        if (f22[0].a != 1 || f22[0].p != 2 || f22[0].q != 3 || f22[0].z != 4 || f22[1].a != 5 || f22[1].p != 6 || f22[1].q != 7 || f22[1].z != 8) return 64;
        if (s22[0].a != 1 || s22[0].p != 2 || s22[0].q != 3 || s22[0].z != 4 || s22[1].a != 5 || s22[1].p != 6 || s22[1].q != 7 || s22[1].z != 8) return 65;
        if (b22[0].a != 1 || b22[0].p != 2 || b22[0].q != 3 || b22[0].z != 4 || b22[1].a != 5 || b22[1].p != 6 || b22[1].q != 7 || b22[1].z != 8) return 66;
    }
    {   /* R23 */
        static struct E s23[2] = { { 1, 2, 3, 4 }, 5, 6, 7, 8 };
        struct E b23[2] = { { 1, 2, 3, 4 }, 5, 6, 7, 8 };
        if (f23[0].a != 1 || f23[0].p != 2 || f23[0].q != 3 || f23[0].z != 4 || f23[1].a != 5 || f23[1].p != 6 || f23[1].q != 7 || f23[1].z != 8) return 67;
        if (s23[0].a != 1 || s23[0].p != 2 || s23[0].q != 3 || s23[0].z != 4 || s23[1].a != 5 || s23[1].p != 6 || s23[1].q != 7 || s23[1].z != 8) return 68;
        if (b23[0].a != 1 || b23[0].p != 2 || b23[0].q != 3 || b23[0].z != 4 || b23[1].a != 5 || b23[1].p != 6 || b23[1].q != 7 || b23[1].z != 8) return 69;
    }
    {   /* R24 */
        static struct F s24[2] = { 1, 2, 3, 4, 5, 6 };
        struct F b24[2] = { 1, 2, 3, 4, 5, 6 };
        if (f24[0].p != 1 || f24[0].q != 2 || f24[0].z != 3 || f24[1].p != 4 || f24[1].q != 5 || f24[1].z != 6) return 70;
        if (s24[0].p != 1 || s24[0].q != 2 || s24[0].z != 3 || s24[1].p != 4 || s24[1].q != 5 || s24[1].z != 6) return 71;
        if (b24[0].p != 1 || b24[0].q != 2 || b24[0].z != 3 || b24[1].p != 4 || b24[1].q != 5 || b24[1].z != 6) return 72;
    }
    {   /* R25 */
        static struct O s25[2] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
        struct O b25[2] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
        if (f25[0].e.a != 1 || f25[0].e.p != 2 || f25[0].e.q != 3 || f25[0].e.z != 4 || f25[0].k != 5 || f25[1].e.a != 6 || f25[1].e.p != 7 || f25[1].e.q != 8 || f25[1].e.z != 9 || f25[1].k != 10) return 73;
        if (s25[0].e.a != 1 || s25[0].e.p != 2 || s25[0].e.q != 3 || s25[0].e.z != 4 || s25[0].k != 5 || s25[1].e.a != 6 || s25[1].e.p != 7 || s25[1].e.q != 8 || s25[1].e.z != 9 || s25[1].k != 10) return 74;
        if (b25[0].e.a != 1 || b25[0].e.p != 2 || b25[0].e.q != 3 || b25[0].e.z != 4 || b25[0].k != 5 || b25[1].e.a != 6 || b25[1].e.p != 7 || b25[1].e.q != 8 || b25[1].e.z != 9 || b25[1].k != 10) return 75;
    }
    {   /* R26 */
        static union V s26[2] = { 1, 2, 3, 4 };
        union V b26[2] = { 1, 2, 3, 4 };
        if (f26[0].p != 1 || f26[0].q != 2 || f26[1].p != 3 || f26[1].q != 4) return 76;
        if (s26[0].p != 1 || s26[0].q != 2 || s26[1].p != 3 || s26[1].q != 4) return 77;
        if (b26[0].p != 1 || b26[0].q != 2 || b26[1].p != 3 || b26[1].q != 4) return 78;
    }
    return 0;
}
