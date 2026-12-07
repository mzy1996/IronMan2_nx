// OpenAL stub for the Switch port: tracks source state so the game's state machine keeps working,
// but does not mix audio yet (documented limitation).
//
// Playback is *simulated* in time: a source that is playing reports AL_PLAYING until the duration of
// its buffer(s) has elapsed and then goes back to AL_STOPPED, and AL_BUFFERS_PROCESSED advances the
// same way.  Without that, any game code waiting for a sound to finish (menu music, a one-shot effect
// before the next state) waits forever.
#include <string.h>

#include <AL/al.h>

#include "nx_syscalls.h"

#define MAX_SOURCES 256
#define MAX_BUFFERS 1024

typedef struct {
    ALuint id;
    ALint state;
    ALint buffer;
    ALint looping;
    ALfloat gain;
    ALfloat pitch;
    ALint queued;
    uint64_t started_us; // when alSourcePlay() was called
    uint64_t length_us;  // simulated duration of the attached/queued data
} src_rec;

typedef struct {
    ALuint id;
    ALsizei size;
    ALsizei freq;
    ALenum fmt;
} buf_rec;

static src_rec srcs[MAX_SOURCES];
static buf_rec bufs[MAX_BUFFERS];
static ALuint next_src = 1, next_buf = 1;
struct ALCdevice_struct { int dummy; };
struct ALCcontext_struct { int dummy; };
static struct ALCdevice_struct g_dev;
static struct ALCcontext_struct g_ctx;
static int g_ctx_current;
static ALenum g_err;

ALenum alGetError(void) {
    ALenum e = g_err;
    g_err = AL_NO_ERROR;
    return e;
}

static src_rec *find_src(ALuint id) {
    for (int i = 0; i < MAX_SOURCES; i++)
        if (srcs[i].id == id) return &srcs[i];
    return NULL;
}
static buf_rec *find_buf(ALuint id) {
    for (int i = 0; i < MAX_BUFFERS; i++)
        if (bufs[i].id == id) return &bufs[i];
    return NULL;
}

// ---------------------------------------------------------------- simulated playback clock
static uint64_t now_us(void) { return nx_sys_time_us(); }

// Duration of a buffer in microseconds, from its OpenAL format (0 if unknown).
static uint64_t buf_us(const buf_rec *b) {
    if (!b || !b->freq || b->size <= 0) return 0;
    int ch = (b->fmt == AL_FORMAT_STEREO16 || b->fmt == AL_FORMAT_STEREO8) ? 2 : 1;
    int bytes = (b->fmt == AL_FORMAT_MONO8 || b->fmt == AL_FORMAT_STEREO8) ? 1 : 2;
    uint64_t frames = (uint64_t)b->size / (uint64_t)(ch * bytes);
    return frames * 1000000ull / (uint64_t)b->freq;
}

// Advance a source's state to the present.  Called before any state query.
static void src_tick(src_rec *s) {
    if (s->state != AL_PLAYING) return;
    uint64_t len = s->length_us;
    if (!len) { // no duration known: assume 1 s so the state machine can still advance
        len = 1000000ull;
    }
    uint64_t elapsed = now_us() - s->started_us;
    if (elapsed < len) return;
    if (s->looping) {
        // Restart the loop from the current position, keeping the remainder.
        s->started_us += (elapsed / len) * len;
        return;
    }
    s->state = AL_STOPPED;
}

void alGenSources(ALsizei n, ALuint *out) {
    for (ALsizei k = 0; k < n; k++) {
        for (int i = 0; i < MAX_SOURCES; i++) {
            if (!srcs[i].id) {
                memset(&srcs[i], 0, sizeof(srcs[i]));
                srcs[i].id = next_src++;
                srcs[i].state = AL_INITIAL;
                srcs[i].gain = 1.0f;
                srcs[i].pitch = 1.0f;
                if (out) out[k] = srcs[i].id;
                break;
            }
        }
    }
}

void alDeleteSources(ALsizei n, const ALuint *ids) {
    for (ALsizei k = 0; k < n; k++) {
        src_rec *s = find_src(ids[k]);
        if (s) s->id = 0;
    }
}

ALboolean alIsSource(ALuint id) { return find_src(id) ? 1 : 0; }

void alGenBuffers(ALsizei n, ALuint *out) {
    for (ALsizei k = 0; k < n; k++) {
        for (int i = 0; i < MAX_BUFFERS; i++) {
            if (!bufs[i].id) {
                memset(&bufs[i], 0, sizeof(bufs[i]));
                bufs[i].id = next_buf++;
                if (out) out[k] = bufs[i].id;
                break;
            }
        }
    }
}

void alDeleteBuffers(ALsizei n, const ALuint *ids) {
    for (ALsizei k = 0; k < n; k++) {
        buf_rec *b = find_buf(ids[k]);
        if (b) b->id = 0;
    }
}

ALboolean alIsBuffer(ALuint id) { return find_buf(id) ? 1 : 0; }

void alBufferData(ALuint id, ALenum fmt, const ALvoid *data, ALsizei size, ALsizei freq) {
    (void)data;
    buf_rec *b = find_buf(id);
    if (!b) { g_err = AL_INVALID_NAME; return; }
    b->fmt = fmt;
    b->size = size;
    b->freq = freq;
}

void alBufferf(ALuint id, ALenum p, ALfloat v) {
    (void)id; (void)p; (void)v;
}
void alBufferi(ALuint id, ALenum p, ALint v) {
    (void)id; (void)p; (void)v;
}
void alGetBufferi(ALuint id, ALenum p, ALint *v) {
    buf_rec *b = find_buf(id);
    if (!b || !v) { if (v) *v = 0; return; }
    switch (p) {
    case AL_SIZE: *v = b->size; break;
    case AL_FREQUENCY: *v = b->freq; break;
    case AL_BITS: *v = 16; break;
    case AL_CHANNELS: *v = (b->fmt == AL_FORMAT_STEREO16 || b->fmt == AL_FORMAT_STEREO8) ? 2 : 1; break;
    default: *v = 0; break;
    }
}
void alGetBufferf(ALuint id, ALenum p, ALfloat *v) {
    ALint i = 0;
    alGetBufferi(id, p, &i);
    if (v) *v = (ALfloat)i;
}

void alSourcePlay(ALuint id) {
    src_rec *s = find_src(id);
    if (!s) return;
    // The simulated duration comes from the attached buffer, or from the queued ones.
    uint64_t len = buf_us(find_buf((ALuint)s->buffer));
    if (!len && s->queued > 0) {
        for (int i = 0; i < MAX_BUFFERS; i++)
            if (bufs[i].id) len += buf_us(&bufs[i]);
    }
    s->length_us = len;
    s->started_us = now_us();
    s->state = AL_PLAYING;
}
void alSourceStop(ALuint id) {
    src_rec *s = find_src(id);
    if (s) s->state = AL_STOPPED;
}
void alSourcePause(ALuint id) {
    src_rec *s = find_src(id);
    if (s && s->state == AL_PLAYING) s->state = AL_PAUSED;
}
void alSourceRewind(ALuint id) {
    src_rec *s = find_src(id);
    if (s) s->state = AL_INITIAL;
}
void alSourcePlayv(ALsizei n, const ALuint *ids) {
    for (ALsizei i = 0; i < n; i++) alSourcePlay(ids[i]);
}
void alSourceStopv(ALsizei n, const ALuint *ids) {
    for (ALsizei i = 0; i < n; i++) alSourceStop(ids[i]);
}
void alSourcePausev(ALsizei n, const ALuint *ids) {
    for (ALsizei i = 0; i < n; i++) alSourcePause(ids[i]);
}
void alSourceRewindv(ALsizei n, const ALuint *ids) {
    for (ALsizei i = 0; i < n; i++) alSourceRewind(ids[i]);
}

void alSourcef(ALuint id, ALenum p, ALfloat v) {
    src_rec *s = find_src(id);
    if (!s) return;
    if (p == AL_GAIN) s->gain = v;
    else if (p == AL_PITCH) s->pitch = v;
}
void alSourcei(ALuint id, ALenum p, ALint v) {
    src_rec *s = find_src(id);
    if (!s) return;
    if (p == AL_BUFFER) s->buffer = v;
    else if (p == AL_LOOPING) s->looping = v;
}
void alSource3f(ALuint id, ALenum p, ALfloat a, ALfloat b, ALfloat c) {
    (void)id; (void)p; (void)a; (void)b; (void)c;
}
void alSource3i(ALuint id, ALenum p, ALint a, ALint b, ALint c) {
    (void)id; (void)p; (void)a; (void)b; (void)c;
}
void alSourcefv(ALuint id, ALenum p, const ALfloat *v) {
    (void)id; (void)p; (void)v;
}
void alSourceiv(ALuint id, ALenum p, const ALint *v) {
    (void)id; (void)p; (void)v;
}
void alGetSourcei(ALuint id, ALenum p, ALint *v) {
    if (!v) return;
    src_rec *s = find_src(id);
    if (!s) { *v = 0; return; }
    src_tick(s); // advance the simulated playback so a finished sound reports AL_STOPPED
    switch (p) {
    case AL_SOURCE_STATE: *v = s->state; break;
    case AL_BUFFER: *v = s->buffer; break;
    case AL_LOOPING: *v = s->looping; break;
    case AL_BUFFERS_QUEUED: *v = s->queued; break;
    case AL_BUFFERS_PROCESSED: {
        // Every queued buffer is consumed once the simulated playback has run out.
        if (s->state == AL_STOPPED || s->state == AL_INITIAL) *v = s->queued;
        else *v = 0;
        break;
    }
    default: *v = 0; break;
    }
}
void alGetSourcef(ALuint id, ALenum p, ALfloat *v) {
    src_rec *s = find_src(id);
    if (!v) return;
    if (!s) { *v = 0; return; }
    *v = (p == AL_GAIN) ? s->gain : (p == AL_PITCH ? s->pitch : 0.0f);
}
void alGetSource3f(ALuint id, ALenum p, ALfloat *a, ALfloat *b, ALfloat *c) {
    (void)id; (void)p;
    if (a) *a = 0;
    if (b) *b = 0;
    if (c) *c = 0;
}
void alGetSourcefv(ALuint id, ALenum p, ALfloat *v) {
    alGetSourcef(id, p, v);
}
void alGetSourceiv(ALuint id, ALenum p, ALint *v) { alGetSourcei(id, p, v); }

void alSourceQueueBuffers(ALuint id, ALsizei n, const ALuint *buf) {
    (void)buf;
    src_rec *s = find_src(id);
    if (s) s->queued += n;
}
void alSourceUnqueueBuffers(ALuint id, ALsizei n, ALuint *buf) {
    src_rec *s = find_src(id);
    if (s) s->queued = (s->queued > n) ? s->queued - n : 0;
    for (ALsizei i = 0; i < n; i++)
        if (buf) buf[i] = 0;
}

void alListenerf(ALenum p, ALfloat v) {
    (void)p; (void)v;
}
void alListeneri(ALenum p, ALint v) {
    (void)p; (void)v;
}
void alListener3f(ALenum p, ALfloat a, ALfloat b, ALfloat c) {
    (void)p; (void)a; (void)b; (void)c;
}
void alListenerfv(ALenum p, const ALfloat *v) {
    (void)p; (void)v;
}
void alGetListenerf(ALenum p, ALfloat *v) {
    (void)p;
    if (v) *v = 0;
}
void alGetListener3f(ALenum p, ALfloat *a, ALfloat *b, ALfloat *c) {
    (void)p;
    if (a) *a = 0;
    if (b) *b = 0;
    if (c) *c = 0;
}
void alGetListenerfv(ALenum p, ALfloat *v) {
    alGetListenerf(p, v);
}

void alDistanceModel(ALenum m) { (void)m; }
void alDopplerFactor(ALfloat v) { (void)v; }
void alDopplerVelocity(ALfloat v) { (void)v; }
void alSpeedOfSound(ALfloat v) { (void)v; }
void alEnable(ALenum c) { (void)c; }
void alDisable(ALenum c) { (void)c; }
ALboolean alIsEnabled(ALenum c) {
    (void)c;
    return 1;
}
ALboolean alIsExtensionPresent(const ALchar *name) {
    (void)name;
    return 0;
}
ALenum alGetEnumValue(const ALchar *name) {
    (void)name;
    return 0;
}
const ALchar *alGetString(ALenum p) {
    (void)p;
    return (const ALchar *)"OpenAL stub";
}
void alGetInteger(ALenum p, ALint *v) {
    (void)p;
    if (v) *v = 0;
}
void alGetFloat(ALenum p, ALfloat *v) {
    (void)p;
    if (v) *v = 0;
}
void alGetBoolean(ALenum p, ALboolean *v) {
    (void)p;
    if (v) *v = 0;
}

ALCdevice *alcOpenDevice(const ALCchar *name) {
    (void)name;
    return &g_dev;
}
ALCboolean alcCloseDevice(ALCdevice *d) {
    (void)d;
    return 1;
}
ALCcontext *alcCreateContext(ALCdevice *d, const ALCint *attr) {
    (void)d; (void)attr;
    return &g_ctx;
}
ALCboolean alcDestroyContext(ALCcontext *c) {
    (void)c;
    return 1;
}
ALCboolean alcMakeContextCurrent(ALCcontext *c) {
    g_ctx_current = c != 0;
    return 1;
}
ALCcontext *alcGetCurrentContext(void) { return g_ctx_current ? &g_ctx : 0; }
ALCdevice *alcGetContextsDevice(ALCcontext *c) {
    (void)c;
    return &g_dev;
}
void alcProcessContext(ALCcontext *c) { (void)c; }
void alcSuspendContext(ALCcontext *c) { (void)c; }
ALCenum alcGetError(ALCdevice *d) {
    (void)d;
    return 0;
}
const ALCchar *alcGetString(ALCdevice *d, ALCenum p) {
    (void)d; (void)p;
    return (const ALCchar *)"OpenAL stub";
}
void alcGetIntegerv(ALCdevice *d, ALCenum p, ALCsizei size, ALCint *v) {
    (void)d; (void)p; (void)size;
    if (v) *v = 0;
}
ALCboolean alcIsExtensionPresent(ALCdevice *d, const ALCchar *name) {
    (void)d; (void)name;
    return 0;
}
void *alcGetProcAddress(ALCdevice *d, const ALCchar *name) {
    (void)d; (void)name;
    return 0;
}
