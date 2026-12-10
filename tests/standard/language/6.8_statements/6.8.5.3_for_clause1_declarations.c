/* 6.8.5.3_for_clause1_declarations.c — LANG-6.8.5.3-02 (#174 c). Verify=exit.
 * 6.8.5p3 / 6.8.5.3p1: clause-1 of a for statement may be a full declaration:
 * any declarator (pointer, array, qualified) and more than one
 * init-declarator, each in scope for the rest of the declaration and the
 * loop, and only there (6.8.5p5). Rows R1-R8 and R10 failed before #174 (c)
 * (R10 on its own: in #174's report its error was hidden behind the parse
 * errors of the lines before it); R9, R11 and R12 already compiled and guard
 * against a regression. One row per line. */
struct N { int v; struct N *next; };

int main(void) {
    int a[3] = { 1, 2, 3 };
    char str[] = "ab";
    struct N n2 = { 2, 0 }, n1 = { 1, &n2 };
    int s;
    s = 0; for (int *p = a; p != a + 3; ++p) s += *p;               if (s != 6) return 1;   /* R1 pointer */
    s = 0; for (char *q = str; *q; q++) s += 1;                     if (s != 2) return 2;   /* R2 pointer */
    s = 0; for (const int *r = a; r != a + 1; ++r) s += *r;         if (s != 1) return 3;   /* R3 qualified pointee */
    s = 0; for (int *const t = a; s < 100; ) { s += *t; break; }    if (s != 1) return 4;   /* R4 const pointer */
    s = 0; for (int k[2] = { 3, 4 }; s < 1; ) s += k[0] + k[1];     if (s != 7) return 5;   /* R5 array */
    s = 0; for (int i = 0, j = 5; i < 1; i++) s = j;                if (s != 5) return 6;   /* R6 two declarators */
    s = 0; for (int i = 0, j; i < 1; i++) { j = 7; s = j; }         if (s != 7) return 7;   /* R7 second without initializer */
    s = 0; for (int k[2] = { 3, 4 }, *q = a; s < 1; ) s += k[1] + *q; if (s != 5) return 8; /* R8 array and pointer */
    s = 0; for (int i = 0; i < 3; i++) s += i;                      if (s != 3) return 9;   /* R9 single declarator */
    s = 0; for (struct N *m = &n1; m; m = m->next) s += m->v;       if (s != 3) return 10;  /* R10 struct pointer */
    s = 0; for (const int k = 2; s < 1; ) s += k;                   if (s != 2) return 11;  /* R11 const scalar */
    { int i = 100; for (int i = 0; i < 3; i++) ; if (i != 100) return 12; }                 /* R12 scope ends with the loop */
    return 0;
}
