/* LANG-6.10.6-03 — the standard pragmas FENV_ACCESS (7.6.1) and
 * CX_LIMITED_RANGE (7.3.4) are recognized in every on-off-switch state
 * (6.10.6p2), as #pragma directives and through the _Pragma operator
 * (6.10.9), including _Pragma produced by macro expansion. wvmcc accepts them
 * with no effect and does not check their placement (docs/spec.md).
 * Verify: no warning or error; returns 0 on success, distinct non-zero on the
 * first failed check. */
#pragma STDC FENV_ACCESS ON
#pragma STDC FENV_ACCESS OFF
#pragma STDC FENV_ACCESS DEFAULT
#pragma STDC CX_LIMITED_RANGE ON
#pragma STDC CX_LIMITED_RANGE OFF
#pragma STDC CX_LIMITED_RANGE DEFAULT

#define DO_PRAGMA(x) _Pragma(#x)
DO_PRAGMA(STDC FENV_ACCESS DEFAULT)
DO_PRAGMA(STDC CX_LIMITED_RANGE DEFAULT)

static double scaled(double x) {
#pragma STDC FENV_ACCESS ON
#pragma STDC CX_LIMITED_RANGE ON
    return x * 2.0;
}

static double halved(double x) {
    _Pragma("STDC FENV_ACCESS OFF")
    _Pragma("STDC CX_LIMITED_RANGE OFF")
    return x / 2.0;
}

int main(void) {
    double d = 1.5;
    /* Placement is not checked: after a declaration inside a block. */
#pragma STDC FENV_ACCESS DEFAULT
#pragma STDC CX_LIMITED_RANGE DEFAULT
    if (scaled(d) != 3.0) return 1;
    if (halved(d) != 0.75) return 2;
    return 0;
}
