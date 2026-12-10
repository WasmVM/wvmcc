/* LANG-6.10.6-03 controls — FP_CONTRACT keeps being accepted with no
 * diagnostic, as a directive, through _Pragma, and after a declaration inside
 * a block (placement is not checked).
 * Verify: no warning or error; returns 0 on success. */
#pragma STDC FP_CONTRACT ON

int main(void) {
    _Pragma("STDC FP_CONTRACT OFF")
    double a = 1.5, b = 2.0, c = 0.25;
#pragma STDC FP_CONTRACT DEFAULT
    if (a * b + c != 3.25) return 1;
    return 0;
}
