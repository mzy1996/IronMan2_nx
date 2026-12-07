// Software GLES1 rasterizer for the host harness.
//
// The host test has no window, and the original "null" backend only recorded calls - which meant the
// game's frames were never actually drawn, so there was nothing to look at (and no way to tell a
// rendering bug from an asset bug).  This file implements the subset of GLES1 the game uses, so a
// presented frame can be dumped as an image:
//
//   matrices   glMatrixMode / LoadIdentity / LoadMatrixf / MultMatrixf / Push / Pop / Orthof
//   viewport   glViewport / glScissor
//   clear      glClearColor / glClear
//   arrays     gl(Vertex|TexCoord|Color)Pointer + glEnableClientState
//   textures   glGenTextures / glBindTexture / glTexImage2D (+ sub-image, compressed is skipped)
//   draw       glDrawArrays / glDrawElements: TRIANGLES, TRIANGLE_STRIP, TRIANGLE_FAN
//   fragment   texture * vertex colour (MODULATE/REPLACE), alpha blend, alpha test, depth test
//
// Set NX_GLSOFT=1 to enable it (and NX_GLDUMP=<dir> to write a PPM per presented frame).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vitaGL.h>

#include "../host/nx_host.h"

#define MAX_TEX 512
#define FB_MAX 1024

typedef struct {
    GLuint id;
    int w, h;
    uint32_t *rgba;
} soft_tex;

static soft_tex g_tex[MAX_TEX];
static GLuint g_bound_tex;
static GLuint g_next_tex = 1;

// ---------------------------------------------------------------- call trace
// NX_GLTRACE=1 logs the state calls around the first frames (what the sprite pipeline does while the
// framebuffer object is bound), which is how the "nothing is drawn" case is diagnosed.
static int g_trace_budget;
static int trace_on(void) {
    static int v = -1;
    if (v < 0) {
        v = getenv("NX_GLTRACE") ? 1 : 0;
        g_trace_budget = v ? 160 : 0;
    }
    return v && g_trace_budget > 0;
}
#define TRACE(...)                        \
    do {                                  \
        if (trace_on()) {                 \
            g_trace_budget--;             \
            nx_logf("[GLTRACE] " __VA_ARGS__); \
        }                                 \
    } while (0)

// ---------------------------------------------------------------- framebuffer
// g_fb/g_fbw/g_fbh are the *current render target*: the window (g_main_*) or, while a framebuffer
// object with a colour texture is bound, that texture's pixels (render-to-texture, which is how the
// game draws its 3D/2D scene before blitting it to the screen).
static uint32_t g_main_fb[FB_MAX * FB_MAX];
static int g_main_w = 320, g_main_h = 480;
static uint32_t *g_fb = g_main_fb;
static float g_zbuf[FB_MAX * FB_MAX];
static int g_fbw = 320, g_fbh = 480;
static int g_fb_dirty;
static int g_tri_count;
static int g_writes_fbo, g_writes_main;
static int g_draws_fbo, g_draws_main, g_clears_fbo;

static int g_viewport[4] = {0, 0, 320, 480};
static int g_scissor[4] = {0, 0, 320, 480};
static int g_scissor_on;
static float g_clear[4] = {0, 0, 0, 1};
static float g_cur_color[4] = {1, 1, 1, 1};
static int g_blend, g_depth, g_alpha_test, g_texture_2d;
static GLenum g_blend_src = GL_SRC_ALPHA, g_blend_dst = GL_ONE_MINUS_SRC_ALPHA;
static GLenum g_alpha_func = GL_ALWAYS;
static float g_alpha_ref;
static GLenum g_texenv = GL_MODULATE;
static GLenum g_depth_func = GL_LEQUAL;
static int g_depth_mask = 1;

// ---------------------------------------------------------------- matrices
typedef struct {
    float m[16];
    float stack[32][16];
    int sp;
} mat_state;

static mat_state g_proj, g_mv, g_texm;
static mat_state *g_cur = &g_mv;

static void mat_identity(float *m) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

static void mat_mul(float *dst, const float *a, const float *b) { // dst = a * b (column major)
    float r[16];
    for (int c = 0; c < 4; c++)
        for (int rw = 0; rw < 4; rw++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + rw] * b[c * 4 + k];
            r[c * 4 + rw] = s;
        }
    memcpy(dst, r, sizeof(r));
}

// glGetFloatv: el juego guarda y restaura sus matrices con glGetFloatv + glLoadMatrixf.  Con el stub
// vacio recibia ceros y las volvia a cargar como matriz todo-cero, colapsando la escena al centro.
void glGetFloatv(GLenum pname, GLfloat *data) {
    if (!data) return;
    switch (pname) {
    case 0x0BA6: memcpy(data, g_mv.m, 16 * sizeof(float)); return;   // MODELVIEW_MATRIX
    case 0x0BA7: memcpy(data, g_proj.m, 16 * sizeof(float)); return; // PROJECTION_MATRIX
    case 0x0BA8: memcpy(data, g_texm.m, 16 * sizeof(float)); return; // TEXTURE_MATRIX
    case 0x0BA2: data[0] = (float)g_viewport[0]; data[1] = (float)g_viewport[1]; // VIEWPORT
                 data[2] = (float)g_viewport[2]; data[3] = (float)g_viewport[3]; return;
    case 0x0B00: data[0] = g_cur_color[0]; data[1] = g_cur_color[1]; // CURRENT_COLOR
                 data[2] = g_cur_color[2]; data[3] = g_cur_color[3]; return;
    case 0x0C22: data[0] = g_clear[0]; data[1] = g_clear[1]; data[2] = g_clear[2]; data[3] = g_clear[3]; return;
    case 0x0B70: data[0] = 0.0f; data[1] = 1.0f; return;             // DEPTH_RANGE
    case 0x0B11: data[0] = 1.0f; return;                             // POINT_SIZE
    case 0x0B21: data[0] = 1.0f; return;                             // LINE_WIDTH
    default: return;
    }
}
void glMatrixMode(GLenum mode) {
    { static int d; if (d < 10) { d++; nx_logf("[GLSOFT] MatrixMode 0x%04X", mode); } }
    if (mode == GL_PROJECTION) g_cur = &g_proj;
    else if (mode == GL_TEXTURE) g_cur = &g_texm;
    else g_cur = &g_mv;
}
void glLoadIdentity(void) { mat_identity(g_cur->m); }
static struct { int mode; uint32_t g; float m0, m5, m12, m15; } g_mring[8];
static int g_mring_n;
void glLoadMatrixf(const GLfloat *m) {
    { static int d; if (d < 4 && g_cur == &g_proj && m && m[0] < 0.005f && m[0] > 0.0f) { d++; nx_logf("[GLSOFT] proj-load guest=0x%08X [%g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g]", (uint32_t)((const uint8_t *)m - g_guest_mem) + g_guest_base, m[0],m[1],m[2],m[3],m[4],m[5],m[6],m[7],m[8],m[9],m[10],m[11],m[12],m[13],m[14],m[15]); } }
    // NX_GLTRANSPOSE=1: transpone las matrices al cargarlas (experimento; ver PORT_STATUS 82).\n    // No arregla el problema porque m[15] esta en la diagonal y el transpuesto lo deja igual.
    if (m && getenv("NX_GLTRANSPOSE")) {
        float t4[16];
        for (int r = 0; r < 4; r++)
            for (int cc = 0; cc < 4; cc++) t4[cc * 4 + r] = m[r * 4 + cc];
        memcpy(g_cur->m, t4, sizeof(t4));
        return;
    }
    if (m) { int i = g_mring_n++ & 7; g_mring[i].mode = (g_cur == &g_proj) ? 1 : (g_cur == &g_mv) ? 0 : 2;
             g_mring[i].g = (uint32_t)((const uint8_t *)m - g_guest_mem) + g_guest_base;
             g_mring[i].m0 = m[0]; g_mring[i].m5 = m[5]; g_mring[i].m12 = m[12]; g_mring[i].m15 = m[15]; }
    {   // Diagnostico: puntero de invitado + los 16 floats de la primera matriz de un frame.
        static int d;
        if (d < 500 && m) {
            d++;
            uint32_t g = (uint32_t)((const uint8_t *)m - g_guest_mem) + g_guest_base;
            // NX_WATCH_MATRIX=<n>: poner un store-watch en las 16 palabras de la n-esima matriz que se
            // cargue, para ver que codigo la escribe en el frame siguiente.
            if (getenv("NX_WATCH_MATRIX") && d == atoi(getenv("NX_WATCH_MATRIX"))) {
                nx_store_watch_add(g, 10);          // m[0]\n                nx_store_watch_add(g + 60, 10);     // m[15]
                nx_logf("[GLSOFT] store-watches en la matriz 0x%08X (16 palabras)", g);
            }
            if (m[15] != 0.0f) nx_logf("[GLSOFT] LoadMatrixf mode=%s guest=0x%08X [%g %g %g %g | %g %g %g %g | %g %g %g %g | %g %g %g %g]",
                    g_cur == &g_proj ? "proj" : (g_cur == &g_mv ? "mv" : "tex"), g,
                    m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7],
                    m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
        }
    }
    { static int d; if (d < 10) { d++; nx_logf("[GLSOFT] LoadMatrixf mode=%s m0=%.4f m5=%.4f m12=%.4f m13=%.4f m3=%.4f", g_cur == &g_proj ? "proj" : (g_cur == &g_mv ? "mv" : "tex"), m[0], m[5], m[12], m[13], m[3]); } }
    memcpy(g_cur->m, m, sizeof(g_cur->m));
}
void glMultMatrixf(const GLfloat *m) { mat_mul(g_cur->m, g_cur->m, m); }
void glPushMatrix(void) {
    if (g_cur->sp < 31) memcpy(g_cur->stack[++g_cur->sp], g_cur->m, sizeof(g_cur->m));
}
void glPopMatrix(void) {
    if (g_cur->sp > 0) memcpy(g_cur->m, g_cur->stack[g_cur->sp--], sizeof(g_cur->m));
}
void glOrthof(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f) {
    float m[16];
    mat_identity(m);
    m[0] = 2.0f / (r - l);
    m[5] = 2.0f / (t - b);
    m[10] = -2.0f / (f - n);
    m[12] = -(r + l) / (r - l);
    m[13] = -(t + b) / (t - b);
    m[14] = -(f + n) / (f - n);
    mat_mul(g_cur->m, g_cur->m, m);
}
void glOrthox(GLfixed l, GLfixed r, GLfixed b, GLfixed t, GLfixed n, GLfixed f) {
    glOrthof(l / 65536.0f, r / 65536.0f, b / 65536.0f, t / 65536.0f, n / 65536.0f, f / 65536.0f);
}

// Fixed-point variants: GLES1 code (this game included) often uses them.  Missing them leaves the
// matrix at identity, which is what put every scene vertex at absurd screen coordinates.
void glLoadMatrixx(const GLfixed *m) {
    { static int d; if (d < 10) { d++; nx_logf("[GLSOFT] LoadMatrixx mode=%s m0=%d m5=%d m12=%d m13=%d", g_cur == &g_proj ? "proj" : (g_cur == &g_mv ? "mv" : "tex"), m[0], m[5], m[12], m[13]); } }
    float f[16];
    for (int i = 0; i < 16; i++) f[i] = m[i] / 65536.0f;
    glLoadMatrixf(f);
}
void glMultMatrixx(const GLfixed *m) {
    float f[16];
    for (int i = 0; i < 16; i++) f[i] = m[i] / 65536.0f;
    glMultMatrixf(f);
}
void glTranslatex(GLfixed x, GLfixed y, GLfixed z) {
    glTranslatef(x / 65536.0f, y / 65536.0f, z / 65536.0f);
}
void glScalex(GLfixed x, GLfixed y, GLfixed z) { glScalef(x / 65536.0f, y / 65536.0f, z / 65536.0f); }
void glRotatex(GLfixed ang, GLfixed x, GLfixed y, GLfixed z) {
    glRotatef(ang / 65536.0f, x / 65536.0f, y / 65536.0f, z / 65536.0f);
}
void glFrustumx(GLfixed l, GLfixed r, GLfixed b, GLfixed t, GLfixed n, GLfixed f) {
    glFrustumf(l / 65536.0f, r / 65536.0f, b / 65536.0f, t / 65536.0f, n / 65536.0f, f / 65536.0f);
}
void glFrustumf(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f) {
    float m[16];
    memset(m, 0, sizeof(m));
    m[0] = 2 * n / (r - l);
    m[5] = 2 * n / (t - b);
    m[8] = (r + l) / (r - l);
    m[9] = (t + b) / (t - b);
    m[10] = -(f + n) / (f - n);
    m[11] = -1;
    m[14] = -2 * f * n / (f - n);
    mat_mul(g_cur->m, g_cur->m, m);
}
void glScalef(GLfloat x, GLfloat y, GLfloat z) {
    float m[16];
    mat_identity(m);
    m[0] = x, m[5] = y, m[10] = z;
    mat_mul(g_cur->m, g_cur->m, m);
}
void glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    float m[16];
    mat_identity(m);
    m[12] = x, m[13] = y, m[14] = z;
    mat_mul(g_cur->m, g_cur->m, m);
}
void glRotatef(GLfloat ang, GLfloat x, GLfloat y, GLfloat z) {
    float m[16], a = ang * 3.14159265358979f / 180.0f, c = cosf(a), s = sinf(a), len = sqrtf(x * x + y * y + z * z);
    if (len < 1e-6f) return;
    x /= len, y /= len, z /= len;
    mat_identity(m);
    m[0] = x * x * (1 - c) + c, m[1] = y * x * (1 - c) + z * s, m[2] = x * z * (1 - c) - y * s;
    m[4] = x * y * (1 - c) - z * s, m[5] = y * y * (1 - c) + c, m[6] = y * z * (1 - c) + x * s;
    m[8] = x * z * (1 - c) + y * s, m[9] = y * z * (1 - c) - x * s, m[10] = z * z * (1 - c) + c;
    mat_mul(g_cur->m, g_cur->m, m);
}

// ---------------------------------------------------------------- state
void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    { static int d; if (d < 8) { d++; nx_logf("[GLSOFT] glViewport(%d,%d,%d,%d)", x, y, w, h); } }
    g_viewport[0] = x, g_viewport[1] = y, g_viewport[2] = w, g_viewport[3] = h;
    if (w > 0 && h > 0 && w <= FB_MAX && h <= FB_MAX && (w > g_fbw || h > g_fbh)) {
        g_fbw = w, g_fbh = h; // grow the target to the largest viewport seen
    }
}
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    g_scissor[0] = x, g_scissor[1] = y, g_scissor[2] = w, g_scissor[3] = h;
}
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { g_clear[0] = r, g_clear[1] = g, g_clear[2] = b, g_clear[3] = a; }
void glClear(GLbitfield mask) {
    TRACE("Clear 0x%X target=%s", mask, g_fb == g_main_fb ? "main" : "fbo");
    if (g_fb != g_main_fb) g_clears_fbo++;
    uint32_t c = ((uint32_t)(g_clear[3] * 255) << 24) | ((uint32_t)(g_clear[2] * 255) << 16) |
                 ((uint32_t)(g_clear[1] * 255) << 8) | (uint32_t)(g_clear[0] * 255);
    for (int y = 0; y < g_fbh; y++)
        for (int x = 0; x < g_fbw; x++) {
            if (mask & GL_COLOR_BUFFER_BIT) g_fb[y * g_fbw + x] = c;
            if (mask & GL_DEPTH_BUFFER_BIT) g_zbuf[y * g_fbw + x] = 1.0f;
        }
    g_fb_dirty = 1;
}
void glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { g_cur_color[0] = r, g_cur_color[1] = g, g_cur_color[2] = b, g_cur_color[3] = a; }
void glColor4x(GLfixed r, GLfixed g, GLfixed b, GLfixed a) {
    glColor4f(r / 65536.0f, g / 65536.0f, b / 65536.0f, a / 65536.0f);
}
void glColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
    glColor4f(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
}
void glEnable(GLenum cap) {
    if (cap == GL_BLEND) g_blend = 1;
    else if (cap == GL_DEPTH_TEST) g_depth = 1;
    else if (cap == GL_ALPHA_TEST) g_alpha_test = 1;
    else if (cap == GL_TEXTURE_2D) g_texture_2d = 1;
    else if (cap == GL_SCISSOR_TEST) g_scissor_on = 1;
}
void glDisable(GLenum cap) {
    if (cap == GL_BLEND) g_blend = 0;
    else if (cap == GL_DEPTH_TEST) g_depth = 0;
    else if (cap == GL_ALPHA_TEST) g_alpha_test = 0;
    else if (cap == GL_TEXTURE_2D) g_texture_2d = 0;
    else if (cap == GL_SCISSOR_TEST) g_scissor_on = 0;
}
void glBlendFunc(GLenum s, GLenum d) { g_blend_src = s, g_blend_dst = d; }
void glDepthFunc(GLenum f) { g_depth_func = f; }
void glDepthMask(GLboolean f) { g_depth_mask = f ? 1 : 0; }
void glAlphaFunc(GLenum f, GLfloat ref) { g_alpha_func = f, g_alpha_ref = ref; }
void glTexEnvi(GLenum t, GLenum p, GLint v) {
    (void)t;
    if (p == GL_TEXTURE_ENV_MODE) g_texenv = (GLenum)v;
}
void glTexEnvf(GLenum t, GLenum p, GLfloat v) { glTexEnvi(t, p, (GLint)v); }

// ---------------------------------------------------------------- textures
static soft_tex *tex_find(GLuint id) {
    for (int i = 0; i < MAX_TEX; i++)
        if (g_tex[i].id == id) return &g_tex[i];
    return NULL;
}
void glGenTextures(GLsizei n, GLuint *out) {
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = g_next_tex++;
        for (int k = 0; k < MAX_TEX; k++)
            if (!g_tex[k].id) {
                g_tex[k].id = id;
                break;
            }
        if (out) out[i] = id;
    }
}
void glDeleteTextures(GLsizei n, const GLuint *ids) {
    for (GLsizei i = 0; i < n; i++)
        for (int k = 0; k < MAX_TEX; k++)
            if (g_tex[k].id == ids[i]) {
                free(g_tex[k].rgba);
                memset(&g_tex[k], 0, sizeof(g_tex[k]));
            }
}
void glBindTexture(GLenum target, GLuint id) {
    (void)target;
    g_bound_tex = id;
}

// ---------------------------------------------------------------- framebuffer objects
// Only colour attachments backed by a texture are honoured; depth/stencil renderbuffers are ignored
// (the depth test uses the single zbuf below, which is enough for this game's 2D-heavy path).
typedef struct {
    GLuint id;
    GLuint color_tex;
} soft_fbo;

static soft_fbo g_fbo[64];
static GLuint g_bound_fbo;
static GLuint g_next_fbo = 1;

static void rt_bind_main(void) {
    g_fb = g_main_fb;
    g_fbw = g_main_w;
    g_fbh = g_main_h;
}

static void rt_bind_fbo(void) {
    soft_fbo *f = NULL;
    for (int i = 0; i < 64; i++)
        if (g_fbo[i].id == g_bound_fbo) f = &g_fbo[i];
    { static int d; if (d < 6 && g_bound_fbo) { d++; nx_logf("[GLSOFT] rt_bind_fbo id=%u f=%p color_tex=%u", g_bound_fbo, (void*)f, f ? f->color_tex : 0); } }
    if (!g_bound_fbo || !f || !f->color_tex) {
        rt_bind_main();
        return;
    }
    soft_tex *t = tex_find(f->color_tex);
    { static int d; if (d < 6) { d++; nx_logf("[GLSOFT] rt_bind_fbo tex_find(%u)=%p", f->color_tex, (void*)t); } }
    if (!t) {
        rt_bind_main();
        return;
    }
    // Allocate the attachment at the current viewport size the first time it is bound.
    if (!t->rgba || t->w <= 0 || t->h <= 0) {
        t->w = g_viewport[2] > 0 ? g_viewport[2] : g_main_w;
        t->h = g_viewport[3] > 0 ? g_viewport[3] : g_main_h;
        if (t->w > FB_MAX) t->w = FB_MAX;
        if (t->h > FB_MAX) t->h = FB_MAX;
        free(t->rgba);
        t->rgba = (uint32_t *)calloc((size_t)t->w * t->h, 4);
        for (int i = 0; t->rgba && i < t->w * t->h; i++) t->rgba[i] = 0xFF000000u;
    }
    g_fb = t->rgba;
    g_fbw = t->w;
    g_fbh = t->h;
}

void glGenFramebuffers(GLsizei n, GLuint *out) {
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = g_next_fbo++;
        for (int k = 0; k < 64; k++)
            if (!g_fbo[k].id) {
                g_fbo[k].id = id;
                break;
            }
        if (out) out[i] = id;
    }
}
void glDeleteFramebuffers(GLsizei n, const GLuint *ids) {
    for (GLsizei i = 0; i < n; i++)
        for (int k = 0; k < 64; k++)
            if (g_fbo[k].id == ids[i]) memset(&g_fbo[k], 0, sizeof(g_fbo[k]));
}
void glBindFramebuffer(GLenum target, GLuint id) {
    (void)target;
    {
        static int d, nz;
        if (id) nz++;
        if ((d++ % 200) == 0) nx_logf("[GLSOFT] BindFramebuffer %u (llamadas=%d, con fbo!=0: %d)", id, d, nz);
        if (0) {
        }
    }
    g_bound_fbo = id;
    rt_bind_fbo();
}
void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    (void)target;
    (void)textarget;
    (void)level;
    {
        static int d;
        if (d < 12) {
            d++;
            nx_logf("[GLSOFT] FboTex attach=0x%04X tex=%u (fbo %u)", attachment, texture, g_bound_fbo);
        }
    }
    if (attachment != GL_COLOR_ATTACHMENT0) return;
    for (int i = 0; i < 64; i++)
        if (g_fbo[i].id == g_bound_fbo) {
            g_fbo[i].color_tex = texture;
            rt_bind_fbo();
            return;
        }
}
void glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum rt, GLuint rb) {
    (void)target;
    (void)attachment;
    (void)rt;
    (void)rb; // depth/stencil: ignored
}
void glGenRenderbuffers(GLsizei n, GLuint *out) {
    static GLuint next = 1;
    for (GLsizei i = 0; i < n; i++)
        if (out) out[i] = next++;
}
void glBindRenderbuffer(GLenum target, GLuint rb) {
    (void)target;
    (void)rb;
}
void glRenderbufferStorage(GLenum target, GLenum fmt, GLsizei w, GLsizei h) {
    (void)target;
    (void)fmt;
    (void)w;
    (void)h;
}
void glDeleteRenderbuffers(GLsizei n, const GLuint *rb) {
    (void)n;
    (void)rb;
}

static uint32_t conv_pixel(GLenum format, GLenum type, const uint8_t *p, int idx) {
    uint8_t r = 255, g = 255, b = 255, a = 255;
    if (type == GL_UNSIGNED_BYTE) {
        const uint8_t *s = p;
        if (format == GL_RGBA) r = s[idx * 4 + 0], g = s[idx * 4 + 1], b = s[idx * 4 + 2], a = s[idx * 4 + 3];
        else if (format == GL_RGB) r = s[idx * 3 + 0], g = s[idx * 3 + 1], b = s[idx * 3 + 2];
        else if (format == GL_LUMINANCE_ALPHA) r = g = b = s[idx * 2 + 0], a = s[idx * 2 + 1];
        else if (format == GL_LUMINANCE) r = g = b = s[idx];
        else if (format == GL_ALPHA) a = s[idx];
        else if (format == GL_BGRA) r = s[idx * 4 + 2], g = s[idx * 4 + 1], b = s[idx * 4 + 0], a = s[idx * 4 + 3];
    } else if (type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1 ||
               type == GL_UNSIGNED_SHORT_5_6_5) {
        const uint16_t *s = (const uint16_t *)p;
        uint16_t v = s[idx];
        if (type == GL_UNSIGNED_SHORT_4_4_4_4) {
            r = (uint8_t)(((v >> 12) & 0xF) * 17), g = (uint8_t)(((v >> 8) & 0xF) * 17);
            b = (uint8_t)(((v >> 4) & 0xF) * 17), a = (uint8_t)((v & 0xF) * 17);
        } else if (type == GL_UNSIGNED_SHORT_5_6_5) {
            r = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31), g = (uint8_t)(((v >> 5) & 0x3F) * 255 / 63);
            b = (uint8_t)((v & 0x1F) * 255 / 31);
        } else {
            r = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31), g = (uint8_t)(((v >> 6) & 0x1F) * 255 / 31);
            b = (uint8_t)(((v >> 1) & 0x1F) * 255 / 31), a = (v & 1) ? 255 : 0;
        }
    }
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

void glTexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height, GLint border,
                  GLenum format, GLenum type, const GLvoid *data) {
    (void)target;
    (void)internalFormat;
    (void)border;
    if (level != 0) return;
    soft_tex *t = tex_find(g_bound_tex);
    if (!t) return;
    if (width <= 0 || height <= 0 || width > FB_MAX || height > FB_MAX) return;
    t->w = width, t->h = height;
    free(t->rgba);
    t->rgba = (uint32_t *)malloc((size_t)width * height * 4);
    if (!t->rgba) return;
    if (data) {
        for (int i = 0; i < width * height; i++) t->rgba[i] = conv_pixel(format, type, (const uint8_t *)data, i);
    } else {
        memset(t->rgba, 0, (size_t)width * height * 4);
    }
}

void glTexSubImage2D(GLenum target, GLint level, GLint xoff, GLint yoff, GLsizei width, GLsizei height, GLenum format,
                     GLenum type, const GLvoid *data) {
    (void)target;
    if (level != 0 || !data) return;
    soft_tex *t = tex_find(g_bound_tex);
    if (!t || !t->rgba) return;
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            int dx = xoff + x, dy = yoff + y;
            if (dx < 0 || dy < 0 || dx >= t->w || dy >= t->h) continue;
            t->rgba[dy * t->w + dx] = conv_pixel(format, type, (const uint8_t *)data, y * width + x);
        }
}

// ---------------------------------------------------------------- vertex buffers
// The game draws through VBOs (the guest's gles.c wraps glBindBuffer/glBufferData), so the pointers
// given to gl*Pointer are byte offsets into the buffer that was bound at that moment - not addresses.
typedef struct {
    GLuint id;
    uint8_t *data;
    size_t size;
} soft_buf;

static soft_buf g_bufs[128];
static GLuint g_bound_array_buf, g_bound_elem_buf;
static GLuint g_next_buf = 1;

static soft_buf *buf_find(GLuint id) {
    for (int i = 0; i < 128; i++)
        if (g_bufs[i].id == id) return &g_bufs[i];
    return NULL;
}

void glGenBuffers(GLsizei n, GLuint *out) {
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = g_next_buf++;
        for (int k = 0; k < 128; k++)
            if (!g_bufs[k].id) {
                g_bufs[k].id = id;
                break;
            }
        if (out) out[i] = id;
    }
}
void glDeleteBuffers(GLsizei n, const GLuint *ids) {
    for (GLsizei i = 0; i < n; i++)
        for (int k = 0; k < 128; k++)
            if (g_bufs[k].id == ids[i]) {
                free(g_bufs[k].data);
                memset(&g_bufs[k], 0, sizeof(g_bufs[k]));
            }
}
void glBindBuffer(GLenum target, GLuint id) {
    { static int n; if (id) n++; static int d; if ((d++ % 300) == 0) nx_logf("[GLSOFT] BindBuffer total=%d con_id_distinto=%d", d, n); }
    if (target == GL_ELEMENT_ARRAY_BUFFER) g_bound_elem_buf = id;
    else g_bound_array_buf = id;
}
void glBufferData(GLenum target, GLsizei size, const void *data, GLenum usage) {
    (void)usage;
    GLuint id = (target == GL_ELEMENT_ARRAY_BUFFER) ? g_bound_elem_buf : g_bound_array_buf;
    soft_buf *b = buf_find(id);
    if (!b) return;
    free(b->data);
    b->size = (size_t)size;
    b->data = (uint8_t *)malloc((size_t)size ? (size_t)size : 1);
    if (b->data && data) memcpy(b->data, data, (size_t)size);
    else if (b->data) memset(b->data, 0, (size_t)size);
}
void glBufferSubData(GLenum target, GLintptr off, GLsizeiptr size, const void *data) {
    GLuint id = (target == GL_ELEMENT_ARRAY_BUFFER) ? g_bound_elem_buf : g_bound_array_buf;
    soft_buf *b = buf_find(id);
    if (!b || !b->data || !data) return;
    if ((size_t)off + (size_t)size > b->size) return;
    memcpy(b->data + off, data, (size_t)size);
}

// Pointer for a client-array entry: absolute when no buffer was bound, buffer+offset otherwise.
static const void *resolve_ptr(const void *p, GLuint buf) {
    if (!buf) return p;
    soft_buf *b = buf_find(buf);
    if (!b || !b->data) return NULL;
    size_t off = (size_t)(uintptr_t)p;
    if (off >= b->size) return NULL;
    return b->data + off;
}

// ---------------------------------------------------------------- client arrays
static struct {
    int on, size, stride;
    GLenum type;
    const void *ptr;
    GLuint buf;
} g_va, g_tca, g_ca;

void glEnableClientState(GLenum a) {
    TRACE("EnableClientState 0x%04X", a);
    if (a == GL_VERTEX_ARRAY) g_va.on = 1;
    else if (a == GL_TEXTURE_COORD_ARRAY) g_tca.on = 1;
    else if (a == GL_COLOR_ARRAY) g_ca.on = 1;
}
void glDisableClientState(GLenum a) {
    TRACE("DisableClientState 0x%04X", a);
    if (getenv("NX_KEEPVA") && a == GL_VERTEX_ARRAY) return;  // diagnostico
          if (a == GL_VERTEX_ARRAY) g_va.on = 0;
    else if (a == GL_TEXTURE_COORD_ARRAY) g_tca.on = 0;
    else if (a == GL_COLOR_ARRAY) g_ca.on = 0;
}
static float read_f(GLenum type, const uint8_t *p);  // definida mas abajo
static int g_vp_calls;

void glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p) {
    g_vp_calls++;
    { static const void *last; static int d; if (p != last && g_vp_calls > 2000 && d < 12) { d++; last = p; uint32_t g = p ? (uint32_t)((const uint8_t *)p - g_guest_mem) + g_guest_base : 0;
        nx_logf("[GLSOFT] VP cambia -> 0x%08X (size=%d stride=%d buf=%u)", g, size, stride, g_bound_array_buf); } }
    TRACE("VertexPointer size=%d type=0x%04X stride=%d p=%p buf=%u", size, type, stride, p, g_bound_array_buf);
    {   // Diagnostico: puntero de invitado + primeros vertices, para ver si el array tiene datos.
        static int d;
        if (d < 12) {
            d++;
            uint32_t g = p ? (uint32_t)((const uint8_t *)p - g_guest_mem) + g_guest_base : 0;
            const uint8_t *base = (const uint8_t *)resolve_ptr(p, g_bound_array_buf);
            nx_logf("[GLSOFT] VertexPointer guest=0x%08X buf=%u size=%d type=0x%04X base=%p v0=%g v1=%g v2=%g v3=%g",
                    g, g_bound_array_buf, size, type, (void *)base,
                    size > 0 ? read_f(type, base) : 0.0f, size > 0 ? read_f(type, base + 4) : 0.0f,
                    size > 0 ? read_f(type, base + 8) : 0.0f, size > 0 ? read_f(type, base + 12) : 0.0f);
        }
    }
    g_va.size = size, g_va.type = type, g_va.stride = stride, g_va.ptr = p, g_va.buf = g_bound_array_buf;
}
void glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p) {
    g_tca.size = size, g_tca.type = type, g_tca.stride = stride, g_tca.ptr = p, g_tca.buf = g_bound_array_buf;
}
void glColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p) {
    g_ca.size = size, g_ca.type = type, g_ca.stride = stride, g_ca.ptr = p, g_ca.buf = g_bound_array_buf;
}

// ---------------------------------------------------------------- draw
typedef struct {
    float x, y, z, w; // screen space (y down) + depth
    float u, v;
    float r, g, b, a;
} vtx;

static float read_f(GLenum type, const uint8_t *p) {
    switch (type) {
    case GL_FLOAT: {
        float f;
        memcpy(&f, p, 4);
        return f;
    }
    case GL_FIXED: {
        int32_t v;
        memcpy(&v, p, 4);
        return v / 65536.0f;
    }
    case GL_SHORT: {
        int16_t v;
        memcpy(&v, p, 2);
        return v / 32768.0f;
    }
    case GL_BYTE:
        return ((const int8_t *)p)[0] / 128.0f;
    case GL_UNSIGNED_SHORT: {
        uint16_t v;
        memcpy(&v, p, 2);
        return v / 65535.0f;
    }
    case GL_UNSIGNED_BYTE:
        return p[0] / 255.0f;
    default:
        return 0;
    }
}

static int fetch_vertex(int i, vtx *o) {
    // El runtime invitado cachea el estado de los arrays de cliente y no siempre vuelve a activarlos,
    // asi que un puntero valido basta: en la practica el juego siempre llama a glVertexPointer antes.
    { const void *vb = resolve_ptr(g_va.ptr, g_va.buf); if (!g_va.ptr || !vb) { static int d; if (d < 6) { d++;
        nx_logf("[GLSOFT] fetch-FALLO i=%d ptr=%p on=%d buf=%u vbase=%p", i, g_va.ptr, g_va.on, g_va.buf, vb); } } }
    if (!g_va.ptr) return 0;
    const uint8_t *vbase = (const uint8_t *)resolve_ptr(g_va.ptr, g_va.buf);
    if (!vbase) return 0;
    int vsz = g_va.size ? g_va.size : 3;
    int vstride = g_va.stride ? g_va.stride : vsz * 4;
    const uint8_t *vp = vbase + (size_t)i * vstride;
    float v[4] = {0, 0, 0, 1};
    for (int k = 0; k < vsz && k < 4; k++) v[k] = read_f(g_va.type, vp + k * 4);

    // clip = P * M * v
    float mv[4];
    for (int r = 0; r < 4; r++)
        mv[r] = g_mv.m[0 * 4 + r] * v[0] + g_mv.m[1 * 4 + r] * v[1] + g_mv.m[2 * 4 + r] * v[2] +
                g_mv.m[3 * 4 + r] * v[3];
    float c[4];
    for (int r = 0; r < 4; r++)
        c[r] = g_proj.m[0 * 4 + r] * mv[0] + g_proj.m[1 * 4 + r] * mv[1] + g_proj.m[2 * 4 + r] * mv[2] +
               g_proj.m[3 * 4 + r] * mv[3];
    // El juego entrega una proyeccion cuyo w-row es cero (ver PORT_STATUS 63): en GL eso mandaria
    // todos los vertices al infinito.  Con NX_GLFORTHW=1 se asume w=1 para poder ver el resto del
    // pipeline (diagnostico, no semantica de GL).
    // El juego entrega matrices de proyeccion 2D cuya fila w es 0 (ver PORT_STATUS 63); en GL eso
    // manda todo al infinito, pero la intencion es una proyeccion ortografica, donde w = 1.
    if (fabsf(c[3]) < 1e-6f) c[3] = 1.0f;
    float ndc_x = c[0] / c[3], ndc_y = c[1] / c[3], ndc_z = c[2] / c[3];
    o->x = g_viewport[0] + (ndc_x * 0.5f + 0.5f) * g_viewport[2];
    o->y = g_viewport[1] + (ndc_y * 0.5f + 0.5f) * g_viewport[3];
    o->z = ndc_z * 0.5f + 0.5f;
    o->w = c[3];

    o->u = o->v = 0;
    if (g_tca.on && g_tca.ptr) {
        const uint8_t *tbase = (const uint8_t *)resolve_ptr(g_tca.ptr, g_tca.buf);
        if (tbase) {
            int tsz = g_tca.size ? g_tca.size : 2;
            int tstride = g_tca.stride ? g_tca.stride : tsz * 4;
            const uint8_t *tp = tbase + (size_t)i * tstride;
            o->u = read_f(g_tca.type, tp);
            o->v = tsz > 1 ? read_f(g_tca.type, tp + 4) : 0;
        }
        // texture matrix
        float tt[4] = {o->u, o->v, 0, 1}, out[4];
        for (int r = 0; r < 4; r++)
            out[r] = g_texm.m[0 * 4 + r] * tt[0] + g_texm.m[1 * 4 + r] * tt[1] + g_texm.m[3 * 4 + r] * tt[3];
        o->u = out[0], o->v = out[1];
    }
    o->r = g_cur_color[0], o->g = g_cur_color[1], o->b = g_cur_color[2], o->a = g_cur_color[3];
    if (g_ca.on && g_ca.ptr) {
        const uint8_t *cbase = (const uint8_t *)resolve_ptr(g_ca.ptr, g_ca.buf);
        if (cbase) {
            int csz = g_ca.size ? g_ca.size : 4;
            int cstride = g_ca.stride ? g_ca.stride : csz * 4;
            const uint8_t *cp = cbase + (size_t)i * cstride;
            o->r = read_f(g_ca.type, cp);
            o->g = csz > 1 ? read_f(g_ca.type, cp + 4) : 0;
            o->b = csz > 2 ? read_f(g_ca.type, cp + 8) : 0;
            o->a = csz > 3 ? read_f(g_ca.type, cp + 12) : 1;
        }
    }
    return 1;
}

static uint32_t tex_sample(const soft_tex *t, float u, float v, int wrap) {
    if (!t || !t->rgba || t->w <= 0 || t->h <= 0) return 0xFFFFFFFFu;
    int x = (int)floorf(u * t->w);
    int y = (int)floorf(v * t->h);
    if (wrap) {
        x %= t->w;
        y %= t->h;
        if (x < 0) x += t->w;
        if (y < 0) y += t->h;
    } else {
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x >= t->w) x = t->w - 1;
        if (y >= t->h) y = t->h - 1;
    }
    return t->rgba[y * t->w + x];
}

static int alpha_pass(float a) {
    if (!g_alpha_test) return 1;
    switch (g_alpha_func) {
    case GL_NEVER: return 0;
    case GL_LESS: return a < g_alpha_ref;
    case GL_EQUAL: return a == g_alpha_ref;
    case GL_LEQUAL: return a <= g_alpha_ref;
    case GL_GREATER: return a > g_alpha_ref;
    case GL_NOTEQUAL: return a != g_alpha_ref;
    case GL_GEQUAL: return a >= g_alpha_ref;
    default: return 1;
    }
}

static int depth_pass(float z) {
    float d = g_zbuf[0];
    (void)d;
    return 1;
}

static void blend_write(int px, int py, float r, float g, float b, float a, float z) {
    if (px < 0 || py < 0 || px >= g_fbw || py >= g_fbh) return;
    if (g_scissor_on) {
        if (px < g_scissor[0] || py < g_scissor[1] || px >= g_scissor[0] + g_scissor[2] ||
            py >= g_scissor[1] + g_scissor[3])
            return;
    }
    int idx = py * g_fbw + px;
    if (g_depth && g_depth_mask) {
        float cur = g_zbuf[idx];
        int ok = 1;
        switch (g_depth_func) {
        case GL_NEVER: ok = 0; break;
        case GL_LESS: ok = z < cur; break;
        case GL_EQUAL: ok = z == cur; break;
        case GL_LEQUAL: ok = z <= cur; break;
        case GL_GREATER: ok = z > cur; break;
        case GL_GEQUAL: ok = z >= cur; break;
        case GL_NOTEQUAL: ok = z != cur; break;
        default: ok = 1; break;
        }
        if (!ok) return;
        g_zbuf[idx] = z;
    }
    if (g_fb == g_main_fb) g_writes_main++; else g_writes_fbo++;
    uint32_t dst = g_fb[idx];
    float dr = ((dst >> 16) & 0xFF) / 255.0f, dg = ((dst >> 8) & 0xFF) / 255.0f, db = (dst & 0xFF) / 255.0f;
    float da = ((dst >> 24) & 0xFF) / 255.0f;
    float sr = r, sg = g, sb = b, sa = a;
    if (g_blend) {
        // Only the combinations the game uses are distinguished: the default alpha blend, additive and
        // "no blend" (ONE, ZERO).
        if (g_blend_src == GL_ONE && g_blend_dst == GL_ONE) {
            sr = r, sg = g, sb = b, sa = a;
            dr = dr + sr, dg = dg + sg, db = db + sb, da = 1;
        } else if (g_blend_src == GL_ONE && g_blend_dst == GL_ZERO) {
            dr = sr, dg = sg, db = sb, da = sa;
        } else {
            dr = sr * sa + dr * (1 - sa);
            dg = sg * sa + dg * (1 - sa);
            db = sb * sa + db * (1 - sa);
            da = sa + da * (1 - sa);
        }
    } else {
        dr = sr, dg = sg, db = sb, da = sa;
    }
    if (dr > 1) dr = 1;
    if (dg > 1) dg = 1;
    if (db > 1) db = 1;
    if (da > 1) da = 1;
    if (dr < 0) dr = 0;
    if (dg < 0) dg = 0;
    if (db < 0) db = 0;
    if (da < 0) da = 0;
    g_fb[idx] = ((uint32_t)(da * 255) << 24) | ((uint32_t)(dr * 255) << 16) | ((uint32_t)(dg * 255) << 8) |
                (uint32_t)(db * 255);
    g_fb_dirty = 1;
}

static void raster_tri(const vtx *a, const vtx *b, const vtx *c) {
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    { static int d; if (g_fb != g_main_fb && d < 6) { d++; nx_logf("[GLSOFT] tribld (%.1f,%.1f) (%.1f,%.1f) (%.1f,%.1f) area=%.2f", a->x,a->y,b->x,b->y,c->x,c->y,area); } }
    if (fabsf(area) < 1e-6f) return;
    if (area < 0) { // keep a consistent winding
        const vtx *t = b;
        b = c;
        c = t;
        area = -area;
    }
    int minx = (int)floorf(fminf(a->x, fminf(b->x, c->x)));
    int maxx = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    int miny = (int)floorf(fminf(a->y, fminf(b->y, c->y)));
    int maxy = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= g_fbw) maxx = g_fbw - 1;
    if (maxy >= g_fbh) maxy = g_fbh - 1;
    g_tri_count++;
    // A draw issued with a corrupt projection produces absurd coordinates; skip those triangles
    // instead of letting their bounding box cover the screen.
    if (fabsf(a->x) > 20000 || fabsf(b->x) > 20000 || fabsf(c->x) > 20000 || fabsf(a->y) > 20000 ||
        fabsf(b->y) > 20000 || fabsf(c->y) > 20000)
        return;
    { static int dm, df; if (g_fb == g_main_fb ? (dm < 2 && ++dm) : (df < 8 && ++df)) nx_logf("[GLSOFT] tri %s (%.1f,%.1f) (%.1f,%.1f) (%.1f,%.1f) tex=%u area=%.0f", g_fb == g_main_fb ? "main" : "fbo", a->x,a->y,b->x,b->y,c->x,c->y,g_bound_tex, area); }
    if (minx > maxx || miny > maxy) return;

    const soft_tex *t = (g_texture_2d && g_bound_tex) ? tex_find(g_bound_tex) : NULL;
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) / area;
            float w1 = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) / area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float u = w0 * a->u + w1 * b->u + w2 * c->u;
            float v = w0 * a->v + w1 * b->v + w2 * c->v;
            float z = w0 * a->z + w1 * b->z + w2 * c->z;
            float r = w0 * a->r + w1 * b->r + w2 * c->r;
            float g = w0 * a->g + w1 * b->g + w2 * c->g;
            float bl = w0 * a->b + w1 * b->b + w2 * c->b;
            float al = w0 * a->a + w1 * b->a + w2 * c->a;
            if (t && g_texenv != GL_DECAL) {
                uint32_t s = tex_sample(t, u, v, 1);
                float sr = ((s >> 16) & 0xFF) / 255.0f, sg = ((s >> 8) & 0xFF) / 255.0f;
                float sb = (s & 0xFF) / 255.0f, sa = ((s >> 24) & 0xFF) / 255.0f;
                if (g_texenv == GL_REPLACE) {
                    r = sr, g = sg, bl = sb, al = sa;
                } else { // MODULATE
                    r *= sr, g *= sg, bl *= sb, al *= sa;
                }
            }
            if (!alpha_pass(al)) continue;
            blend_write(x, y, r, g, bl, al, z);
        }
    }
}

static void draw_range(GLenum mode, const int *idx, int n) {
    { static int d; if ((d++ % 200) == 0) { vtx t0; int ok = fetch_vertex(idx[0], &t0); nx_logf("[GLSOFT] draw_range mode=0x%04X n=%d idx=%d,%d,%d,%d ok0=%d v0=(%.1f,%.1f)", mode, n, idx[0], n>1?idx[1]:-1, n>2?idx[2]:-1, n>3?idx[3]:-1, ok, t0.x, t0.y); } }
    vtx v[3];
    {
        static int d;
        if (d < 6) {
            d++;
            vtx t0;
            int ok = fetch_vertex(idx[0], &t0);
            {   // los datos pueden rellenarse DESPUES de glVertexPointer: mirar en el momento del draw
                const uint8_t *b0 = (const uint8_t *)resolve_ptr(g_va.ptr, g_va.buf);
                if (b0) nx_logf("[GLSOFT] al-draw n=%d raw: %g %g | %g %g | %g %g | %g %g", n,
                                read_f(g_va.type, b0), read_f(g_va.type, b0 + 4),
                                read_f(g_va.type, b0 + 8), read_f(g_va.type, b0 + 12),
                                read_f(g_va.type, b0 + 16), read_f(g_va.type, b0 + 20),
                                read_f(g_va.type, b0 + 24), read_f(g_va.type, b0 + 28));
            }
            nx_logf("[GLSOFT] fbodraw mode=0x%04X n=%d ok0=%d v0=(%.1f,%.1f) va_on=%d vtype=0x%04X vsz=%d vstride=%d",
                    mode, n, ok, t0.x, t0.y, g_va.on, g_va.type, g_va.size, g_va.stride);
            nx_logf("[GLSOFT]   proj %.4f %.4f %.4f %.4f | mv %.4f %.4f %.4f %.4f | raw v=(%.3f,%.3f,%.3f,%.3f)",
                    g_proj.m[0], g_proj.m[5], g_proj.m[12], g_proj.m[13], g_mv.m[0], g_mv.m[5], g_mv.m[12], g_mv.m[13],
                    g_va.ptr ? ((const float *)g_va.ptr)[0] : 0.0f, g_va.ptr ? ((const float *)g_va.ptr)[1] : 0.0f,
                    g_va.ptr ? ((const float *)g_va.ptr)[2] : 0.0f, g_va.ptr ? ((const float *)g_va.ptr)[3] : 0.0f);
        }
    }
    if (mode == GL_TRIANGLES) {
        for (int i = 0; i + 2 < n; i += 3)
            if (fetch_vertex(idx[i], &v[0]) && fetch_vertex(idx[i + 1], &v[1]) && fetch_vertex(idx[i + 2], &v[2]))
                raster_tri(&v[0], &v[1], &v[2]);
    } else if (mode == GL_TRIANGLE_STRIP) {
        for (int i = 0; i + 2 < n; i++) {
            int a = idx[i], b = idx[i + 1], c = idx[i + 2];
            if (i & 1) { int t = a; a = b; b = t; }
            if (fetch_vertex(a, &v[0]) && fetch_vertex(b, &v[1]) && fetch_vertex(c, &v[2])) {
                { static int d; if (d < 8 && n > 8) { d++;
                    nx_logf("[GLSOFT] strip v0=(%.1f,%.1f) mv0=%.4f proj0=%.4f", v[0].x,v[0].y, g_mv.m[0], g_proj.m[0]);
                    for (int q = 0; q < 4; q++) { int ix = (g_mring_n - 4 + q) & 7;
                        nx_logf("[GLSOFT]   load#%d mode=%d guest=0x%08X m0=%g m5=%g m12=%g m15=%g", q,
                                g_mring[ix].mode, g_mring[ix].g, g_mring[ix].m0, g_mring[ix].m5, g_mring[ix].m12, g_mring[ix].m15); } } }
                raster_tri(&v[0], &v[1], &v[2]);
            }
        }
    } else if (mode == GL_TRIANGLE_FAN) {
        vtx first;
        if (!fetch_vertex(idx[0], &first)) return;
        for (int i = 1; i + 1 < n; i++) {
            v[0] = first;
            if (fetch_vertex(idx[i], &v[1]) && fetch_vertex(idx[i + 1], &v[2])) raster_tri(&v[0], &v[1], &v[2]);
        }
    }
}

void glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    { static int on, off, late, logged;
      if (g_va.on) on++; else off++;
      if (g_bound_fbo) g_draws_fbo++; else g_draws_main++;
      // Muestrear las llamadas de la segunda mitad de la ejecucion (ya sin el arranque).
      if (on + off > 400 && logged < 24) {
          logged++;
          const uint8_t *b0 = (const uint8_t *)resolve_ptr(g_va.ptr, g_va.buf);
          nx_logf("[GLSOFT] draw mode=0x%04X count=%d va=%d buf=%u stride=%d sz=%d target=%s b0=%s",
                  mode, count, g_va.on, g_va.buf, g_va.stride, g_va.size,
                  g_fb == g_main_fb ? "main" : "fbo", b0 ? "ok" : "null");
      } }
    TRACE("DrawArrays mode=0x%04X count=%d verts=%d tex=%d target=%s", mode, count, g_va.on, g_texture_2d && g_bound_tex, g_fb == g_main_fb ? "main" : "fbo");
    static int dbg;
    if (dbg < 8) {
        dbg++;
        nx_logf("[GLSOFT] DrawArrays mode=0x%04X first=%d count=%d verts=%d tex=%d", mode, first, count,
                g_va.on, g_texture_2d && g_bound_tex);
    }
    if (count <= 0 || count > 65536) return;
    int *idx = (int *)malloc(sizeof(int) * (size_t)count);
    if (!idx) return;
    for (int i = 0; i < count; i++) idx[i] = first + i;
    draw_range(mode, idx, count);
    free(idx);
}

void glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices) {
    { static int a, b; if (g_bound_fbo) a++; else b++; static int d; if ((d++ % 200) == 0) { uint32_t gv = g_va.ptr ? (uint32_t)((const uint8_t *)g_va.ptr - g_guest_mem) + g_guest_base : 0; uint32_t gi = indices ? (uint32_t)((const uint8_t *)indices - g_guest_mem) + g_guest_base : 0;
        { int nz = 0, first = -1; const float *fp = (const float *)resolve_ptr(g_va.ptr, g_va.buf); for (int k = 0; k < 512 && fp; k++) { if (fp[k] != 0.0f) { nz++; if (first < 0) first = k; } } nx_logf("[GLSOFT] DrawElements fbo=%d count=%d va=%d vguest=0x%08X nz=%d f=[%g %g %g | %g %g %g | %g %g %g]", a, count, g_va.on, gv, nz, fp?fp[0]:0,fp?fp[1]:0,fp?fp[2]:0,fp?fp[3]:0,fp?fp[4]:0,fp?fp[5]:0,fp?fp[6]:0,fp?fp[7]:0,fp?fp[8]:0); } } }
    TRACE("DrawElements mode=0x%04X count=%d verts=%d target=%s", mode, count, g_va.on, g_fb == g_main_fb ? "main" : "fbo");
    if (count <= 0 || !indices || count > 65536) return;
    const void *ibase = resolve_ptr(indices, g_bound_elem_buf);
    if (!ibase) return;
    int *idx = (int *)malloc(sizeof(int) * (size_t)count);
    if (!idx) return;
    for (int i = 0; i < count; i++) {
        if (type == GL_UNSIGNED_SHORT) idx[i] = ((const uint16_t *)ibase)[i];
        else if (type == GL_UNSIGNED_INT) idx[i] = (int)((const uint32_t *)ibase)[i];
        else idx[i] = ((const uint8_t *)ibase)[i];
    }
    draw_range(mode, idx, count);
    free(idx);
}

// ---------------------------------------------------------------- frame dump
static int glsoft_enabled(void) {
    static int v = -1;
    if (v < 0) v = getenv("NX_GLSOFT") ? 1 : 0;
    return v;
}

static void write_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", g_main_w, g_main_h);
    for (int y = 0; y < g_main_h; y++)
        for (int x = 0; x < g_main_w; x++) {
            uint32_t p = g_main_fb[y * g_main_w + x];
            uint8_t rgb[3] = {(uint8_t)((p >> 16) & 0xFF), (uint8_t)((p >> 8) & 0xFF), (uint8_t)(p & 0xFF)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

// Called by nx_gl_host(op=1) on every present.
void nx_gl_soft_present(void) {
    if (!glsoft_enabled()) return;
    {
        static int dbg;
        if ((dbg++ % 300) == 0) {
            soft_tex *t = tex_find(g_bound_tex);
            nx_logf("[GLSOFT] tris=%d wfbo=%d wmain=%d drawsfbo=%d drawsmain=%d clearsfbo=%d fbo=%u %s tex=%u (%dx%d)",
                    g_tri_count, g_writes_fbo, g_writes_main, g_draws_fbo, g_draws_main, g_clears_fbo, g_bound_fbo, g_fb == g_main_fb ? "main" : "fbo", g_bound_tex, t ? t->w : 0,
                    t ? t->h : 0);
        }
    }
    { static int d; if (d < 3) { d++; soft_tex *tx = tex_find(g_bound_tex); if (tx && tx->rgba) { char pth[128]; snprintf(pth,sizeof pth,"gldump/tex_%u_%dx%d.ppm", tx->id, tx->w, tx->h); FILE *fp=fopen(pth,"wb"); if(fp){ fprintf(fp,"P6\n%d %d\n255\n",tx->w,tx->h); for(int i=0;i<tx->w*tx->h;i++){uint32_t p2=tx->rgba[i];uint8_t rgb[3]={(uint8_t)((p2>>16)&255),(uint8_t)((p2>>8)&255),(uint8_t)(p2&255)};fwrite(rgb,1,3,fp);} fclose(fp);} } } }
    if (!g_fb_dirty) return;
    // Los primeros frames son el arranque (aun negro): saltar unos cuantos y luego muestrear.
    static int seen, n;
    seen++;
    if (seen < 120 || n >= 24) return;
    if (((seen - 120) % 40) != 0) return;
    char path[256];
    snprintf(path, sizeof path, "gldump/frame_%03d.ppm", n++);
    write_ppm(path);
}

// Called by nx_gl_host(op=0) with the requested drawable size.
void nx_gl_soft_init(int w, int h) {
    if (!glsoft_enabled()) return;
    if (w > 0 && w <= FB_MAX) g_main_w = w;
    if (h > 0 && h <= FB_MAX) g_main_h = h;
    g_viewport[0] = 0, g_viewport[1] = 0, g_viewport[2] = g_main_w, g_viewport[3] = g_main_h;
    mat_identity(g_proj.m);
    mat_identity(g_mv.m);
    mat_identity(g_texm.m);
    rt_bind_main();
    for (int i = 0; i < FB_MAX * FB_MAX; i++) {
        g_main_fb[i] = 0xFF000000u;
        g_zbuf[i] = 1.0f;
    }
    nx_logf("[GL] software rasterizer %dx%d (NX_GLSOFT)", g_main_w, g_main_h);
}
