// VitaGL API surface for the guest runtime.
//
// gles.c includes <vitaGL.h> and calls the GL ES 1.x entry points, which on Switch are forwarded to
// mesa GLES1 on the host.  The vendored vitaGL header is reused for constants/prototypes; only the
// GXM/shark types it mentions are stubbed out.
#pragma once

#include <stdint.h>
#include <stddef.h>

typedef int SceGxmTexture;
typedef int SceGxmMultisampleMode;
typedef int shark_opt;

#define SCE_GXM_MULTISAMPLE_NONE 0
#define SCE_GXM_MULTISAMPLE_2X 1
#define SCE_GXM_MULTISAMPLE_4X 2

#include "../../../src/vendor/vitaGL/source/vitaGL.h"
