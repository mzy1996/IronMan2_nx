// GL lifecycle on the host test: no window, no swap.  The optional software rasterizer
// (nx_gl_soft.c, NX_GLSOFT=1) renders the frames and dumps them, which is the only way to see the
// game without hardware.
#include <stdint.h>
#include "nx_host.h"

void nx_gl_soft_init(int w, int h);
void nx_gl_soft_present(void);

int nx_gl_host(uint32_t op, uint32_t a, uint32_t b) {
    static int inited;
    if (op == 0) {
        nx_logf("[GL] init %ux%u (host test: null backend)", a, b);
        nx_gl_soft_init((int)a, (int)b);
        inited = 1;
    } else if (op == 1) {
        static uint32_t swaps;
        if ((swaps++ & 63) == 0) nx_logf("[GL] swap %u", swaps);
        nx_gl_soft_present();
    }
    (void)inited;
    return 0;
}
