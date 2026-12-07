// vitaGL host entry points.  On Switch the EGL/GLES1 context lives on the host; these forward the
// few lifecycle calls the runtime makes.
#include <stdint.h>

#include "nx_syscalls.h"

void vglInitExtended(int legacyPoolSize, int width, int height, int ramThreshhold, int displayMode) {
    (void)legacyPoolSize;
    (void)ramThreshhold;
    (void)displayMode;
    nx_sys3(NX_SYS_GL_HOST, 0, (uint32_t)width, (uint32_t)height);
}

int vglSwapBuffers(int has_commondialog) {
    (void)has_commondialog;
    return (int)nx_sys3(NX_SYS_GL_HOST, 1, 0, 0);
}

void vglUseTripleBuffering(int enable) { nx_sys3(NX_SYS_GL_HOST, 2, (uint32_t)enable, 0); }
