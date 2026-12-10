/* LANG-6.9-02 (#220) — an `extern` object defined in another translation unit
 * resolves at link time: this file and extern_object_two_tu_def.c link
 * together. (The test checks that the two files link; the values the
 * file-scope initializers get are checked by lang-6.6-06-extern-address.) */
extern int ev;
int *getev(void);
int *gq = &ev;
static int *sq = &ev;
int main(void) { int *l = &ev; return (l == getev() ? 0 : 4) + (gq == getev() ? 0 : 1) + (sq == getev() ? 0 : 2); }
