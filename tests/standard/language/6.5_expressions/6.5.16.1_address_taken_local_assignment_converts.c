/* LANG-6.5.16.1-05 — Simple assignment to an address-taken automatic object
 * converts the right operand to the object's type before storing it, exactly
 * as it does for a register-resident local (ISO C17 6.5.16.1p2).
 *
 * Companion to LANG-6.5.16.1-04; same defect (#121), one branch over. Taking a
 * local's address moves it from a Wasm local to a shadow-stack slot in mem[1],
 * and that path did not convert the right operand at all — it stored the raw
 * value through a store instruction sized for the object's type. So
 * `long n; n = 3;` pushed an i32 into an `i64.store` and the emitted module
 * failed its own validation, naming the function and a byte offset rather than
 * the declaration. Without the address-of, the same three lines compiled:
 * a plain local is assigned with `local.tee`, which needed no staging value. */

static long readLong(const long *p)     { return *p; }
static int readInt(const int *p)        { return *p; }
static double readDouble(const double *p) { return *p; }
static float readFloat(const float *p)  { return *p; }
static int isNull(char *const *p)       { return *p == (void *)0; }

int main(void)
{
    /* int RHS into a 64-bit object. */
    {
        long n;
        n = 3;
        if (readLong(&n) != 3L) return 1;
    }

    /* long RHS into a 32-bit object. */
    {
        int n;
        n = 5L;
        if (readInt(&n) != 5) return 2;
    }

    /* Integer RHS into a floating object, both widths. */
    {
        double d;
        d = 3;
        if (readDouble(&d) != 3.0) return 3;
    }
    {
        float f;
        f = 3;
        if (readFloat(&f) != 3.0f) return 4;
    }

    /* Floating RHS into an integer object: converted toward zero. */
    {
        int n;
        n = 3.9;
        if (readInt(&n) != 3) return 5;
    }

    /* Null pointer constant (an int) into a pointer object. */
    {
        char c = 'x';
        char *p;
        p = &c;
        if (isNull(&p)) return 6;
        p = 0;
        if (!isNull(&p)) return 7;
    }

    /* The value of the assignment expression is the converted value. */
    {
        long n;
        if ((n = 7) != 7L) return 8;
        if (readLong(&n) != 7L) return 9;
    }

    return 0;
}
