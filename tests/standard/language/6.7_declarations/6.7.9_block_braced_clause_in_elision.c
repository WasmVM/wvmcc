/* 6.7.9_block_braced_clause_in_elision.c — LANG-6.7.9-11 (#188). Verify=exit.
 * Block-scope initializers. 6.7.9p17, p20: while brace elision is filling a
 * subaggregate, a braced clause initializes the current subobject and the
 * clauses after it continue from there; 6.7.9p11: the initializer for a
 * scalar may be enclosed in braces. R1-R4 failed before #188; R5-R8 already
 * worked and guard against a regression. One row per line. */
struct In { int x, y; };
struct Out { struct In in; int z; };

int main(void) {
    { struct Out a = { 1, {2}, 3 }; if (a.in.x != 1 || a.in.y != 2 || a.z != 3) return 1; }        /* R1 #188 e2 */
    { struct Out b = { .in.x = 1, {2} }; if (b.in.x != 1 || b.in.y != 2 || b.z != 0) return 2; }   /* R2 #188 e1 */
    { int m[2][2] = { 1, {2}, 3 }; if (m[0][0] != 1 || m[0][1] != 2 || m[1][0] != 3 || m[1][1] != 0) return 3; } /* R3 array */
    { struct In s = { {1}, 2 }; if (s.x != 1 || s.y != 2) return 4; }                              /* R4 braced scalar, no elision */
    { struct Out c = { {1, 2}, 3 }; if (c.in.x != 1 || c.in.y != 2 || c.z != 3) return 5; }        /* R5 */
    { int x = {5}; if (x != 5) return 6; }                                                          /* R6 */
    { struct Out d = { 1, 2, 3 }; if (d.in.x != 1 || d.in.y != 2 || d.z != 3) return 7; }          /* R7 */
    { struct Out e = { .in.x = 1, 2, 3 }; if (e.in.y != 2 || e.z != 3) return 8; }                 /* R8 */
    return 0;
}
