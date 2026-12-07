// NX_PORT workaround: gameswf sizes its hash tables with `log2(size)` (import `_log2`), and in the
// interpreter the libm `log2()` (= `log(x)/ln2`, i.e. libgcc's soft `__divdf3`) comes back with a
// corrupted low word, so the capacity is computed as 0/NaN and the hash never grows - the Flash menu
// load then spins in the linear-probe loop (see nx/docs/PORT_STATUS.md, rounds 45-47).
//
// This override computes log2 with exponent scaling plus a polynomial in the mantissa: no libm, no
// division, so it is accurate to ~1e-4 (plenty for `1 << (int)(log2 + 0.5)`).
#include <stdint.h>

double log2(double x) {
    if (!(x > 0.0) || x > 1e300)
        return x > 1e300 ? 1024.0 : 0.0;
    int e = 0;
    while (x >= 2.0 && e < 1100) {
        x *= 0.5;
        e++;
    }
    while (x < 1.0 && e > -1100) {
        x *= 2.0;
        e--;
    }
    // ln(m), m in [1,2): atanh series in u = m - 1 (no division), 8 terms
    double u = x - 1.0;
    double l = u * (1.0 - u * (0.5 - u * (0.3333333333 - u * (0.25 - u * (0.2 - u * (0.1666666667 -
                u * (0.1428571429 - u * 0.125)))))));
    return (double)e + l * 1.4426950408889634; // 1/ln2
}

float log2f(float x) { return (float)log2((double)x); }
