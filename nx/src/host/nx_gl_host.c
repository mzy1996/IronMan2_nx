// GL lifecycle on the host test: no window, no swap.
#include <stdint.h>
#include "nx_host.h"

int nx_gl_host(uint32_t op, uint32_t a, uint32_t b) {
    static int inited;
    if (op == 0) {
        nx_logf("[GL] init %ux%u (host test: null backend)", a, b);
        inited = 1;
    } else if (op == 1) {
        static uint32_t swaps;
        if ((swaps++ & 63) == 0) nx_logf("[GL] swap %u", swaps);
    }
    (void)inited;
    return 0;
}
