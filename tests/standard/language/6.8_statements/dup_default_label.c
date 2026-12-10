/* LANG-6.8.4.2-02 — at most one `default` label in a switch (6.8.4.2p3). */
int f(int x) { switch (x) { default: return 0; default: return 1; } }
