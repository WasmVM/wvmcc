/* LANG-6.8.1-04 — A labeled-statement's substatement is itself a statement, so
 * a label may be followed directly by another label (ISO C17 6.8.1p1). Grouping
 * `case` values this way — `case 1: case 2: stmt;` — is the ordinary idiom for
 * "these values do the same thing"; the intervening labeled-statement is empty
 * of its own statements and simply falls through to the next label's. */

static unsigned grouped(unsigned k)
{
    switch (k) {
    case 1:
    case 2:
    case 3:
        return 10u;
    default:
        return 0u;
    }
}

static unsigned case_then_default(unsigned k)
{
    switch (k) {
    case 1:
        return 10u;
    case 2:
    default:
        return 0u;
    }
}

static int label_then_label(void)
{
    int n = 0;
    goto second;
first:
second:
    n += 1;
    if (n < 3) goto first;
    return n;
}

int main(void)
{
    if (grouped(1u) != 10u) return 1;
    if (grouped(2u) != 10u) return 2;
    if (grouped(3u) != 10u) return 3;
    if (grouped(4u) != 0u)  return 4;

    if (case_then_default(1u) != 10u) return 5;
    if (case_then_default(2u) != 0u)  return 6;
    if (case_then_default(9u) != 0u)  return 7;

    if (label_then_label() != 3) return 8;
    return 0;
}
