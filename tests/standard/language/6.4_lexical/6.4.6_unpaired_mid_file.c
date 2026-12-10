/* LANG-6.4.6-03 (#217) — `( )` and `[ ]` occur in pairs (6.4.6p3). One test per
 * ROW (-DROW=n); each row leaves one closer out before the next token, and is
 * rejected with "expected ')'" / "expected ']'" at that token, as host cc
 * locates it (tests/standard/CMakeLists.txt). */
int g(int);
#if ROW == 1
int f1(void){ return (0; }
#elif ROW == 2
int a[3;
#elif ROW == 3
int f3(void){ int a[2] = {0}; return a[0; }
#elif ROW == 4
int f(int a;
#elif ROW == 5
int f5(void){ if (1 return 0; return 1; }
#elif ROW == 6
int f6(void){ return g(1; }
#elif ROW == 7
int f7(void){ return (int)(1; }
#else
#error "select a row with -DROW=1..7"
#endif
