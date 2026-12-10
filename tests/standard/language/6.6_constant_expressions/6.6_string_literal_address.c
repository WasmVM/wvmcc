/* #161 — 6.6p9 / 6.4.5p6: a string literal is an array of static storage
 * duration, so its decay to `char *` is an address constant and may
 * initialize an object of static storage duration. Such a pointer used to be
 * left null, and the literal was not emitted at all; array decay of a named
 * array (the control below) already worked.
 * Verify=exit: returns 0 on success, distinct non-zero on the first failed
 * check. */

static const char* const names[2] = {"ab", "cd"};
static const char* single = "ef";
const char* external = "ij";                       /* external linkage */
static const char* offset = "klm" + 1;             /* address constant + integer */
struct entry { int key; const char* text; };
static const struct entry table[2] = {{1, "no"}, {2, "pq"}};
static const char arr[3] = "gh";
static const char* via_array = arr;                /* control: array decay */

static int str_eq(const char* a, const char* b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

int main(void)
{
    static const char* local = "rs";               /* block-scope static */

    if (via_array[0] != 'g') return 1;
    if (single == 0) return 2;
    if (!str_eq(single, "ef")) return 3;
    if (names[0] == 0 || names[1] == 0) return 4;
    if (!str_eq(names[0], "ab") || !str_eq(names[1], "cd")) return 5;
    if (external == 0 || !str_eq(external, "ij")) return 6;
    if (offset == 0 || !str_eq(offset, "lm")) return 7;
    if (table[1].text == 0 || !str_eq(table[1].text, "pq")) return 8;
    if (local == 0 || !str_eq(local, "rs")) return 9;
    return 0;
}
