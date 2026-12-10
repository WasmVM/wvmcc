/* LANG-6.7.1-02 (#222) — 6.7.1p2: at most one storage-class specifier may be
 * given in a declaration's specifiers, except that _Thread_local may appear
 * with static or extern. One test per ROW (-DROW=n); each passes only on the
 * diagnostic at the specifier that breaks the rule, where host cc reports it
 * (tests/standard/CMakeLists.txt). Rows 13-16 repeat one specifier: host cc
 * only warns there; wvmcc rejects them as the constraint requires. */
#if ROW == 1
static extern int x;
#elif ROW == 2
extern static int x;
#elif ROW == 3
typedef static int T;
#elif ROW == 4
static typedef int T;
#elif ROW == 5
typedef extern int T;
#elif ROW == 6
int f(void) { auto register int a = 0; return a; }
#elif ROW == 7
int f(void) { register auto int a = 0; return a; }
#elif ROW == 8
int f(void) { static auto int a = 0; return a; }
#elif ROW == 9
int f(register static int a) { return a; }
#elif ROW == 10
_Thread_local typedef int T;
#elif ROW == 11
int f(void) { _Thread_local auto int a = 0; return a; }
#elif ROW == 12
static _Thread_local extern int x;
#elif ROW == 13
static static int x;
#elif ROW == 14
extern extern int x;
#elif ROW == 15
typedef typedef int T;
#elif ROW == 16
_Thread_local _Thread_local int x;
#else
#error "select a row with -DROW=1..16"
#endif
