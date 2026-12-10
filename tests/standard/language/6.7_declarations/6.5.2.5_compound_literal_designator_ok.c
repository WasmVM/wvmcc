/* 6.5.2.5_compound_literal_designator_ok.c — LANG-6.7.9-11 (#226). Verify=exit.
 * Controls for 6.5.2.5_compound_literal_designator.c: valid designators in a
 * compound literal stay accepted and give host cc's values, at block and file
 * scope. */
struct In { int x, y; };
struct N { struct In in; int z; };

static struct N *gp = &(struct N){ .in.y = 2, .z = 3 };

int main(void) {
    struct N a = (struct N){ .in.y = 2, .z = 3 };
    struct N b = (struct N){ .in = { .x = 4 }, .z = 5 };
    struct In *c = (struct In[2]){ [1].y = 6 };
    int *d = (int[3]){ [2] = 7, [0] = 8 };
    if (a.in.x != 0 || a.in.y != 2 || a.z != 3) return 1;
    if (b.in.x != 4 || b.in.y != 0 || b.z != 5) return 2;
    if (c[0].x != 0 || c[0].y != 0 || c[1].x != 0 || c[1].y != 6) return 3;
    if (d[0] != 8 || d[1] != 0 || d[2] != 7) return 4;
    if (gp->in.x != 0 || gp->in.y != 2 || gp->z != 3) return 5;
    return 0;
}
