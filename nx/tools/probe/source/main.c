/*
 * main.c - ironman2_probe: Nintendo Switch platform bring-up probe.
 *
 * Target: Iron Man 2 (Gameloft, 2010) ported from the PS Vita homebrew port to
 * Nintendo Switch homebrew.  The game uses an OpenGL ES 1.x fixed-function
 * renderer (Irrlicht 1.4.2 + gameswf), so this probe proves that exactly that
 * stack is available before the real port starts:
 *
 *   1. a log file on the SD card (sdmc:/switch/ironman2/probe.log) that also
 *      receives stdout/stderr - there is no console once the GPU is used;
 *   2. libnx applet/appletMainLoop + userAppInit/userAppExit entry points;
 *   3. an EGL display/surface/context created on the default NWindow with
 *      eglBindAPI(EGL_OPENGL_ES_API), EGL_OPENGL_ES_BIT and
 *      EGL_CONTEXT_CLIENT_VERSION = 1 (OpenGL ES 1.x);
 *   4. the GLES1 fixed-function entry points the renderer needs
 *      (glColor4f, glMatrixMode, glLoadIdentity, glVertexPointer,
 *       glDrawArrays, glTexEnvi, glAlphaFunc, glShadeModel, ...);
 *   5. a textured full-screen quad drawn with GL_FIXED vertex data, then
 *      eglSwapBuffers() for a few frames, with every EGL/GL error logged;
 *   6. (memprobe.c) the fixed-address guest-memory strategy.
 *
 * The probe never runs unattended: it draws PROBE_FRAME_COUNT frames and exits
 * so that it is testable on hardware by launching the .nro from hbmenu.
 *
 * BUILD VERIFIED ONLY: no Switch hardware is available in this environment.
 * Everything below is compile/link verified; runtime behaviour is marked
 * "unknown" in nx/docs/PLATFORM.md.
 */

#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>
#include <sys/types.h>

#include <switch.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES/gl.h>

#include "probe.h"

/* ------------------------------------------------------------------------- */
/* Configuration                                                             */
/* ------------------------------------------------------------------------- */

#define PROBE_LOG_DIR        "sdmc:/switch/ironman2"
#define PROBE_LOG_PATH       PROBE_LOG_DIR "/probe.log"
#define PROBE_LOG_FALLBACK   "sdmc:/ironman2_probe.log"

#define PROBE_FRAME_COUNT    3
#define PROBE_FRAME_SLEEP_NS (16ULL * 1000ULL * 1000ULL) /* ~60 Hz pacing */

#define PROBE_SCREEN_W       1280
#define PROBE_SCREEN_H       720

/* ------------------------------------------------------------------------- */
/* Logging                                                                   */
/* ------------------------------------------------------------------------- */

static FILE       *s_log      = NULL;
static const char *s_log_path = "(none)";

/* The Switch system counter ticks at 19.2 MHz. */
static unsigned long long probeUptimeMs(void)
{
    return (unsigned long long)((armGetSystemTick() * 1000ULL) / 19200000ULL);
}

void probeLog(const char *fmt, ...)
{
    va_list ap;
    FILE *out = s_log ? s_log : stdout;

    fprintf(out, "[%8llu ms] ", probeUptimeMs());

    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);

    fputc('\n', out);
    fflush(out);
}

int probeLogOpen(void)
{
    int mkdir_switch_rc = -1, mkdir_switch_errno = 0;
    int mkdir_probe_rc = -1, mkdir_probe_errno = 0;
    int mount_attempted = 0;
    Result mount_rc = 0;
    int fd;

    if (s_log != NULL)
        return 0;

    /*
     * libnx mounts the SD card as the default device during startup, so plain
     * mkdir()/fopen() with an "sdmc:/" prefix normally just works.  The retry
     * after fsdevMountSdmc() covers loaders/libnx builds where that did not
     * happen yet.
     */
    errno = 0;
    mkdir_switch_rc = mkdir("sdmc:/switch", 0777);
    mkdir_switch_errno = errno;

    errno = 0;
    mkdir_probe_rc = mkdir(PROBE_LOG_DIR, 0777);
    mkdir_probe_errno = errno;

    s_log = fopen(PROBE_LOG_PATH, "w");
    s_log_path = PROBE_LOG_PATH;

    if (s_log == NULL) {
        mount_attempted = 1;
        mount_rc = fsdevMountSdmc();

        errno = 0;
        mkdir_switch_rc = mkdir("sdmc:/switch", 0777);
        mkdir_switch_errno = errno;

        errno = 0;
        mkdir_probe_rc = mkdir(PROBE_LOG_DIR, 0777);
        mkdir_probe_errno = errno;

        s_log = fopen(PROBE_LOG_PATH, "w");
        s_log_path = PROBE_LOG_PATH;
    }

    if (s_log == NULL) {
        /* Last resort: SD card root, in case the sub-directory is the problem. */
        s_log = fopen(PROBE_LOG_FALLBACK, "w");
        s_log_path = PROBE_LOG_FALLBACK;
    }

    if (s_log == NULL)
        return -1;

    /* Line buffered: if the app is force-terminated the last lines are on disk. */
    setvbuf(s_log, NULL, _IOLBF, 0);

    /*
     * There is no libnx console when the GPU is in use, so duplicate stdout and
     * stderr into the log file.  After this point printf() also reaches the log.
     */
    fflush(stdout);
    fflush(stderr);
    fd = fileno(s_log);
    if (fd >= 0) {
        (void)dup2(fd, STDOUT_FILENO);
        (void)dup2(fd, STDERR_FILENO);
    }

    probeLog("================================================================");
    probeLog("ironman2_probe - Nintendo Switch platform probe");
    probeLog("built %s %s", __DATE__, __TIME__);
    probeLog("log file          : %s", s_log_path);
    probeLog("mkdir(sdmc:/switch)              = %d (errno=%d)", mkdir_switch_rc, mkdir_switch_errno);
    probeLog("mkdir(sdmc:/switch/ironman2)     = %d (errno=%d)", mkdir_probe_rc, mkdir_probe_errno);
    if (mount_attempted)
        probeLog("fsdevMountSdmc()                 = 0x%08x", mount_rc);
    probeLog("stdout/stderr duplicated into the log (no libnx console used)");
    probeLog("================================================================");

    return 0;
}

void probeLogClose(void)
{
    if (s_log == NULL)
        return;

    probeLog("probe log closing (uptime %llu ms)", probeUptimeMs());
    fflush(s_log);
    fclose(s_log);
    s_log = NULL;
}

/*
 * libnx calls the weak userAppInit/userAppExit hooks around main().  Defining
 * them here proves they link and gives us an early place to start logging.
 */
void userAppInit(void)
{
    (void)probeLogOpen();
}

void userAppExit(void)
{
    probeLogClose();
}

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static const char *safeStr(const char *s)
{
    return (s != NULL) ? s : "(null)";
}

static const char *eglErrorName(EGLint err)
{
    switch (err) {
    case EGL_SUCCESS:             return "EGL_SUCCESS";
    case EGL_NOT_INITIALIZED:     return "EGL_NOT_INITIALIZED";
    case EGL_BAD_ACCESS:          return "EGL_BAD_ACCESS";
    case EGL_BAD_ALLOC:           return "EGL_BAD_ALLOC";
    case EGL_BAD_ATTRIBUTE:       return "EGL_BAD_ATTRIBUTE";
    case EGL_BAD_CONFIG:          return "EGL_BAD_CONFIG";
    case EGL_BAD_CONTEXT:         return "EGL_BAD_CONTEXT";
    case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
    case EGL_BAD_DISPLAY:         return "EGL_BAD_DISPLAY";
    case EGL_BAD_MATCH:           return "EGL_BAD_MATCH";
    case EGL_BAD_NATIVE_PIXMAP:   return "EGL_BAD_NATIVE_PIXMAP";
    case EGL_BAD_NATIVE_WINDOW:   return "EGL_BAD_NATIVE_WINDOW";
    case EGL_BAD_PARAMETER:       return "EGL_BAD_PARAMETER";
    case EGL_BAD_SURFACE:         return "EGL_BAD_SURFACE";
#ifdef EGL_CONTEXT_LOST
    case EGL_CONTEXT_LOST:        return "EGL_CONTEXT_LOST";
#endif
    default:                      return "EGL_UNKNOWN_ERROR";
    }
}

static void logEglResult(const char *what, EGLint err)
{
    probeLog("%-52s eglGetError=0x%04x (%s)",
             what, (unsigned)err, eglErrorName(err));
}

/* ------------------------------------------------------------------------- */
/* EGL / GLES1 state                                                         */
/* ------------------------------------------------------------------------- */

static EGLDisplay s_display = EGL_NO_DISPLAY;
static EGLSurface s_surface = EGL_NO_SURFACE;
static EGLContext s_context = EGL_NO_CONTEXT;
static GLuint     s_texture = 0;

static void logGlString(const char *label, GLenum name)
{
    const GLubyte *value = glGetString(name);

    if (value == NULL) {
        probeLog("%-14s = (NULL) glGetError=0x%04x", label, (unsigned)glGetError());
        return;
    }

    if (name == GL_EXTENSIONS) {
        probeLog("%-14s = %u bytes", label, (unsigned)strlen((const char *)value));
        probeLog("%s", (const char *)value);
    } else {
        probeLog("%-14s = %s", label, (const char *)value);
    }
}

static void logGlInfo(void)
{
    probeLog("--- GL strings (guarded against NULL) ---");
    logGlString("GL_VERSION",    GL_VERSION);
    logGlString("GL_RENDERER",   GL_RENDERER);
    logGlString("GL_VENDOR",     GL_VENDOR);
    logGlString("GL_EXTENSIONS", GL_EXTENSIONS);
}

static void logConfigAttrib(EGLDisplay display, EGLConfig config, EGLint attrib, const char *name)
{
    EGLint value = -1;

    if (eglGetConfigAttrib(display, config, attrib, &value) == EGL_TRUE)
        probeLog("  config %-24s = %d (0x%x)", name, (int)value, (unsigned)value);
    else
        probeLog("  config %-24s = <eglGetConfigAttrib failed>", name);
}

static void logEglConfig(EGLConfig config)
{
    logConfigAttrib(s_display, config, EGL_CONFIG_ID,       "EGL_CONFIG_ID");
    logConfigAttrib(s_display, config, EGL_RENDERABLE_TYPE, "EGL_RENDERABLE_TYPE");
    logConfigAttrib(s_display, config, EGL_SURFACE_TYPE,    "EGL_SURFACE_TYPE");
    logConfigAttrib(s_display, config, EGL_RED_SIZE,        "EGL_RED_SIZE");
    logConfigAttrib(s_display, config, EGL_GREEN_SIZE,      "EGL_GREEN_SIZE");
    logConfigAttrib(s_display, config, EGL_BLUE_SIZE,       "EGL_BLUE_SIZE");
    logConfigAttrib(s_display, config, EGL_ALPHA_SIZE,      "EGL_ALPHA_SIZE");
    logConfigAttrib(s_display, config, EGL_DEPTH_SIZE,      "EGL_DEPTH_SIZE");
    logConfigAttrib(s_display, config, EGL_STENCIL_SIZE,    "EGL_STENCIL_SIZE");
}

/*
 * Display/applet facts.  The port must pick 720p in handheld and 1080p docked,
 * exactly like devkitPro's dynamic_resolution example; this logs which mode the
 * probe is running in so the EGL surface size is explainable.
 */
static void probeDisplayInfo(void)
{
    u32    system_info = 0;
    Result rc = appletGetOperationModeSystemInfo(&system_info);

    probeLog("appletGetOperationModeSystemInfo()                    = 0x%08x (info=0x%08x)",
             rc, system_info);
    probeLog("appletGetOperationMode()                              = %d (0=handheld, 1=console/TV)",
             (int)appletGetOperationMode());
}

static int probeEglInit(NWindow *win)
{
    EGLBoolean ok;
    EGLint     major = 0, minor = 0;
    EGLint     num_configs = 0;
    EGLConfig  config = NULL;

    /*
     * The exact config requested for the port: ES1 renderable, window surface.
     * Note: the EGL token is EGL_WINDOW_BIT; EGL_SURFACE_TYPE is the attribute
     * and EGL_WINDOW_BIT its value (there is no EGL_WINDOW_SURFACE token).
     */
    static const EGLint config_attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT,
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_DEPTH_SIZE,      24,
        EGL_STENCIL_SIZE,    8,
        EGL_NONE
    };

    /* Fallback only used for diagnostics if the ES1 config query returns none. */
    static const EGLint config_attribs_fallback[] = {
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RED_SIZE,        8,
        EGL_GREEN_SIZE,      8,
        EGL_BLUE_SIZE,       8,
        EGL_ALPHA_SIZE,      8,
        EGL_DEPTH_SIZE,      24,
        EGL_STENCIL_SIZE,    8,
        EGL_NONE
    };

    /* Context attributes: EGL_CONTEXT_CLIENT_VERSION = 1 -> OpenGL ES 1.x. */
    static const EGLint context_attribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 1,
        EGL_NONE
    };

    probeLog("--- EGL initialisation ---");

    s_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    probeLog("eglGetDisplay(EGL_DEFAULT_DISPLAY)                    = %p",
             (void *)s_display);
    if (s_display == EGL_NO_DISPLAY) {
        logEglResult("eglGetDisplay", eglGetError());
        return -1;
    }

    ok = eglInitialize(s_display, &major, &minor);
    probeLog("eglInitialize                                         = %d (EGL %d.%d)",
             (int)ok, (int)major, (int)minor);
    if (ok != EGL_TRUE) {
        logEglResult("eglInitialize", eglGetError());
        return -1;
    }

    probeLog("EGL_VENDOR                                            = %s",
             safeStr(eglQueryString(s_display, EGL_VENDOR)));
    probeLog("EGL_VERSION                                           = %s",
             safeStr(eglQueryString(s_display, EGL_VERSION)));
    probeLog("EGL_CLIENT_APIS                                       = %s",
             safeStr(eglQueryString(s_display, EGL_CLIENT_APIS)));

    ok = eglBindAPI(EGL_OPENGL_ES_API);
    probeLog("eglBindAPI(EGL_OPENGL_ES_API)                         = %d", (int)ok);
    if (ok != EGL_TRUE) {
        logEglResult("eglBindAPI(EGL_OPENGL_ES_API)", eglGetError());
        return -1;
    }

    ok = eglChooseConfig(s_display, config_attribs, &config, 1, &num_configs);
    probeLog("eglChooseConfig(ES1|WINDOW_BIT)                       = %d, num_configs = %d",
             (int)ok, (int)num_configs);

    if (ok != EGL_TRUE || num_configs < 1) {
        logEglResult("eglChooseConfig(ES1)", eglGetError());

        /* Diagnostic fallback: ask for any window config and report what came back. */
        num_configs = 0;
        config = NULL;
        ok = eglChooseConfig(s_display, config_attribs_fallback, &config, 1, &num_configs);
        probeLog("eglChooseConfig(fallback, no RENDERABLE_TYPE)         = %d, num_configs = %d",
                 (int)ok, (int)num_configs);
        if (ok != EGL_TRUE || num_configs < 1) {
            logEglResult("eglChooseConfig(fallback)", eglGetError());
            return -1;
        }
        probeLog("WARNING: no EGL_OPENGL_ES_BIT config; continuing with a "
                 "generic window config for diagnostics only");
    }

    logEglConfig(config);

    s_surface = eglCreateWindowSurface(s_display, config, (EGLNativeWindowType)win, NULL);
    probeLog("eglCreateWindowSurface(win=%p)                        = %p",
             (void *)win, (void *)s_surface);
    if (s_surface == EGL_NO_SURFACE) {
        logEglResult("eglCreateWindowSurface", eglGetError());
        return -1;
    }

    s_context = eglCreateContext(s_display, config, EGL_NO_CONTEXT, context_attribs);
    probeLog("eglCreateContext(EGL_CONTEXT_CLIENT_VERSION = 1)      = %p",
             (void *)s_context);
    if (s_context == EGL_NO_CONTEXT) {
        logEglResult("eglCreateContext(ES1)", eglGetError());
        return -1;
    }

    ok = eglMakeCurrent(s_display, s_surface, s_surface, s_context);
    probeLog("eglMakeCurrent(display, surface, surface, context)    = %d", (int)ok);
    if (ok != EGL_TRUE) {
        logEglResult("eglMakeCurrent", eglGetError());
        return -1;
    }

    logEglResult("EGL init complete", eglGetError());
    return 0;
}

static void probeEglExit(void)
{
    probeLog("--- EGL teardown ---");

    if (s_display == EGL_NO_DISPLAY)
        return;

    eglMakeCurrent(s_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

    if (s_context != EGL_NO_CONTEXT) {
        eglDestroyContext(s_display, s_context);
        s_context = EGL_NO_CONTEXT;
    }
    if (s_surface != EGL_NO_SURFACE) {
        eglDestroySurface(s_display, s_surface);
        s_surface = EGL_NO_SURFACE;
    }

    eglTerminate(s_display);
    s_display = EGL_NO_DISPLAY;

    logEglResult("EGL teardown complete", eglGetError());
}

/* ------------------------------------------------------------------------- */
/* GLES1 fixed-function proof                                                */
/* ------------------------------------------------------------------------- */

/*
 * glVertexPointer(GL_FIXED): 16.16 fixed point, which is what the original
 * Irrlicht 1.4.2 ES1 renderer uses for its vertex arrays on some paths.
 * 65536 == 1.0.
 */
static const GLfixed s_quad_fixed[4 * 2] = {
    -65536, -65536,
     65536, -65536,
    -65536,  65536,
     65536,  65536
};

static const GLfixed s_quad_uv_fixed[4 * 2] = {
          0,       0,
      65536,       0,
          0,   65536,
      65536,   65536
};

/* 2x2 RGBA texture uploaded from a plain C array (no image loader involved). */
static const GLubyte s_texture_2x2[2 * 2 * 4] = {
    255,   0,   0, 255,   /* red    */
      0, 255,   0, 255,   /* green  */
      0,   0, 255, 255,   /* blue   */
    255, 255,   0, 255    /* yellow */
};

static void probeFixedFunctionCalls(void)
{
    GLenum err;

    probeLog("--- GLES1 fixed-function entry points (link proof) ---");

    glShadeModel(GL_SMOOTH);
    probeLog("glShadeModel(GL_SMOOTH) called");

    glAlphaFunc(GL_GREATER, 0.01f);
    glEnable(GL_ALPHA_TEST);
    probeLog("glAlphaFunc(GL_GREATER, 0.01) called");

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    probeLog("glColor4f(1,1,1,1) called");

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    probeLog("glMatrixMode + glLoadIdentity called (projection and modelview)");

    /*
     * GLES1 has no plain glTexEnv(); the real entry points are glTexEnvi/f/x/v.
     * glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE) is the call the
     * renderer actually needs.
     */
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    probeLog("glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE) called");

    glEnable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);

    /* Prove both GL_FIXED and GL_FLOAT vertex pointers link; keep GL_FIXED bound. */
    glVertexPointer(2, GL_FLOAT, 0, s_quad_fixed);
    probeLog("glVertexPointer(2, GL_FLOAT, ...) called");
    glVertexPointer(2, GL_FIXED, 0, s_quad_fixed);
    probeLog("glVertexPointer(2, GL_FIXED, ...) called");
    glTexCoordPointer(2, GL_FIXED, 0, s_quad_uv_fixed);

    err = glGetError();
    probeLog("glGetError after fixed-function setup                 = 0x%04x", (unsigned)err);
}

static void probeTextureInit(void)
{
    GLenum err;

    probeLog("--- 2x2 texture upload ---");

    glGenTextures(1, &s_texture);
    probeLog("glGenTextures -> %u", (unsigned)s_texture);

    glBindTexture(GL_TEXTURE_2D, s_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, s_texture_2x2);

    err = glGetError();
    probeLog("glTexImage2D(2x2 RGBA) done, glGetError               = 0x%04x", (unsigned)err);
}

static void probeRenderFrame(int frame)
{
    GLenum     gl_err;
    EGLBoolean swapped;
    EGLint     egl_err;

    glViewport(0, 0, PROBE_SCREEN_W, PROBE_SCREEN_H);
    glClearColor(0.05f, 0.10f, 0.18f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    /* One full-screen textured quad, 4 vertices, GL_FIXED positions/UVs. */
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();

    gl_err  = glGetError();
    swapped = eglSwapBuffers(s_display, s_surface);
    egl_err = eglGetError();

    probeLog("frame %d: glGetError=0x%04x eglSwapBuffers=%d eglGetError=0x%04x (%s)",
             frame, (unsigned)gl_err, (int)swapped, (unsigned)egl_err,
             eglErrorName(egl_err));
}

/* ------------------------------------------------------------------------- */
/* main                                                                      */
/* ------------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    NWindow *win;
    Result   rc;
    int      frames_done = 0;
    int      i;

    (void)argc;
    (void)argv;

    /* Idempotent: userAppInit() usually already did this. */
    if (probeLogOpen() != 0) {
        /* No SD card log available; nothing durable to report to. */
        return 1;
    }

    probeLog("main() entered");

    /*
     * Memory probe first: it needs the log to be usable, and it must not run
     * before libnx/applet startup (it uses svcCreateTransferMemory and friends).
     */
    probeMemory();

    probeDisplayInfo();

    win = nwindowGetDefault();
    probeLog("nwindowGetDefault()                                   = %p", (void *)win);
    if (win == NULL) {
        probeLog("FATAL: no default NWindow");
        probeLogClose();
        return 1;
    }

    rc = nwindowSetDimensions(win, 1920, 1080);
    probeLog("nwindowSetDimensions(win, 1920, 1080)                 = 0x%08x", rc);

    if (probeEglInit(win) != 0) {
        probeLog("FATAL: EGL/GLES1 initialisation failed");
        probeEglExit();
        probeLogClose();
        return 1;
    }

    logGlInfo();
    probeFixedFunctionCalls();
    probeTextureInit();

    probeLog("--- rendering %d frames ---", PROBE_FRAME_COUNT);
    for (i = 0; i < PROBE_FRAME_COUNT; i++) {
        if (appletMainLoop() != true) {
            probeLog("appletMainLoop() returned false before frame %d", i);
            break;
        }

        probeRenderFrame(i);
        frames_done++;

        /* ~16 ms pacing; also gives the compositor a chance to present. */
        svcSleepThread(PROBE_FRAME_SLEEP_NS);
    }
    probeLog("rendered %d frame(s)", frames_done);

    if (s_texture != 0) {
        glDeleteTextures(1, &s_texture);
        s_texture = 0;
        probeLog("glDeleteTextures done, glGetError=0x%04x", (unsigned)glGetError());
    }

    probeEglExit();
    probeLog("main() exiting (compile/link probe finished)");
    probeLogClose();
    return 0;
}
