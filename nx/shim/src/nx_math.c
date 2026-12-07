// NX_PORT workaround: gameswf sizes its hash tables with `log2(size)` (import `_log2`), and in the
// interpreter the libm `log2()` (= `log(x)/ln2`, i.e. libgcc's soft `__divdf3`) comes back with a
// corrupted low word, so the capacity is computed as 0/NaN and the hash never grows - the Flash menu
// load then spins in the linear-probe loop (see nx/docs/PORT_STATUS.md, rounds 45-47).
//
// This override computes log2 with exponent scaling plus a polynomial in the mantissa: no libm, no
// division, so it is accurate to ~1e-4 (plenty for `1 << (int)(log2 + 0.5)`).
#include <stdint.h>
#include <stdio.h>

#include "nx_syscalls.h"

// Depuracion (NX_MATH_TRACE): log2 es la funcion que decide la capacidad de los hash de gameswf.
static void l2_trace(const char *tag, double v) {
    static int n;
    if (n >= 16 || !nx_sys1(NX_SYS_INFO, NX_INFO_DEBUG_TRACE)) return;
    n++;
    union {
        double d;
        uint32_t u[2];
    } x = {v};
    char b[80];
    snprintf(b, sizeof b, "log2 %s=%08X.%08X", tag, x.u[1], x.u[0]);
    nx_sys2(NX_SYS_LOG, 0, (uint32_t)(uintptr_t)b);
}

double log2(double x) {
    l2_trace("in", x);
    if (!(x > 0.0) || x > 1e300) {
        l2_trace("out(edge)", x > 1e300 ? 1024.0 : 0.0);
        return x > 1e300 ? 1024.0 : 0.0;
    }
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
    l2_trace("out", (double)e + l * 1.4426950408889634);
    return (double)e + l * 1.4426950408889634; // 1/ln2
}

float log2f(float x) { return (float)log2((double)x); }
