/* LANG-6.8.2-02 (#203) — the input ends before the closing brace; rejected with
 * "expected '}'" at the end of input, as host cc locates it. */
int main(void){ if (1) { return 0;
