/* LANG-6.4.6-03 (#217) — the input ends inside an open `(` or `[`; rejected with
 * "expected ')'" / "expected ']'" where host cc reports it. */
int main(void){ int a[2]; return a[0;
