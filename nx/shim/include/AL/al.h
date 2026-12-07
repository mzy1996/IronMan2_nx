// OpenAL 1.1 surface used by the game.  The Switch backend does not link openal-soft, so this is a
// state-tracking stub: sources/buffers exist and report plausible states, but nothing is mixed yet.
#pragma once
#include <stdint.h>

typedef char ALboolean;
typedef char ALchar;
typedef signed char ALbyte;
typedef unsigned char ALubyte;
typedef short ALshort;
typedef unsigned short ALushort;
typedef int ALint;
typedef unsigned int ALuint;
typedef int ALsizei;
typedef int ALenum;
typedef float ALfloat;
typedef double ALdouble;
typedef void ALvoid;

typedef struct ALCdevice_struct ALCdevice;
typedef struct ALCcontext_struct ALCcontext;
typedef char ALCboolean;
typedef char ALCchar;
typedef int ALCint;
typedef int ALCenum;
typedef int ALCsizei;

#define AL_NO_ERROR 0
#define AL_INVALID_NAME 0xA001
#define AL_INVALID_ENUM 0xA002
#define AL_INVALID_VALUE 0xA003
#define AL_INVALID_OPERATION 0xA004
#define AL_OUT_OF_MEMORY 0xA005

#define AL_SOURCE_STATE 0x1010
#define AL_INITIAL 0x1011
#define AL_PLAYING 0x1012
#define AL_PAUSED 0x1013
#define AL_STOPPED 0x1014
#define AL_BUFFERS_QUEUED 0x1015
#define AL_BUFFERS_PROCESSED 0x1016
#define AL_BUFFER 0x1009
#define AL_LOOPING 0x1007
#define AL_SOURCE_RELATIVE 0x202
#define AL_GAIN 0x100A
#define AL_PITCH 0x1003
#define AL_POSITION 0x1004
#define AL_VELOCITY 0x1006
#define AL_DIRECTION 0x1005
#define AL_ORIENTATION 0x100F
#define AL_REFERENCE_DISTANCE 0x1020
#define AL_ROLLOFF_FACTOR 0x1021
#define AL_MAX_DISTANCE 0x1023
#define AL_MIN_GAIN 0x100D
#define AL_MAX_GAIN 0x100E
#define AL_CONE_INNER_ANGLE 0x1001
#define AL_CONE_OUTER_ANGLE 0x1002
#define AL_CONE_OUTER_GAIN 0x1022
#define AL_FREQUENCY 0x2001
#define AL_BITS 0x2002
#define AL_CHANNELS 0x2003
#define AL_SIZE 0x2004
#define AL_FORMAT_MONO8 0x1100
#define AL_FORMAT_MONO16 0x1101
#define AL_FORMAT_STEREO8 0x1102
#define AL_FORMAT_STEREO16 0x1103
#define AL_DISTANCE_MODEL 0x2000
#define AL_INVERSE_DISTANCE 0xD002
#define AL_EXT_BUFFER_DATA_STATIC "AL_EXT_buffer_data_static"

ALenum alGetError(void);
void alGenSources(ALsizei n, ALuint *src);
void alDeleteSources(ALsizei n, const ALuint *src);
ALboolean alIsSource(ALuint id);
void alGenBuffers(ALsizei n, ALuint *buf);
void alDeleteBuffers(ALsizei n, const ALuint *buf);
ALboolean alIsBuffer(ALuint id);
void alBufferData(ALuint buf, ALenum fmt, const ALvoid *data, ALsizei size, ALsizei freq);
void alBufferf(ALuint buf, ALenum p, ALfloat v);
void alBufferi(ALuint buf, ALenum p, ALint v);
void alGetBufferi(ALuint buf, ALenum p, ALint *v);
void alGetBufferf(ALuint buf, ALenum p, ALfloat *v);
void alSourcePlay(ALuint s);
void alSourceStop(ALuint s);
void alSourcePause(ALuint s);
void alSourceRewind(ALuint s);
void alSourcePlayv(ALsizei n, const ALuint *s);
void alSourceStopv(ALsizei n, const ALuint *s);
void alSourcePausev(ALsizei n, const ALuint *s);
void alSourceRewindv(ALsizei n, const ALuint *s);
void alSourcef(ALuint s, ALenum p, ALfloat v);
void alSourcei(ALuint s, ALenum p, ALint v);
void alSource3f(ALuint s, ALenum p, ALfloat a, ALfloat b, ALfloat c);
void alSource3i(ALuint s, ALenum p, ALint a, ALint b, ALint c);
void alSourcefv(ALuint s, ALenum p, const ALfloat *v);
void alSourceiv(ALuint s, ALenum p, const ALint *v);
void alGetSourcei(ALuint s, ALenum p, ALint *v);
void alGetSourcef(ALuint s, ALenum p, ALfloat *v);
void alGetSource3f(ALuint s, ALenum p, ALfloat *a, ALfloat *b, ALfloat *c);
void alGetSourcefv(ALuint s, ALenum p, ALfloat *v);
void alGetSourceiv(ALuint s, ALenum p, ALint *v);
void alSourceQueueBuffers(ALuint s, ALsizei n, const ALuint *buf);
void alSourceUnqueueBuffers(ALuint s, ALsizei n, ALuint *buf);
void alListenerf(ALenum p, ALfloat v);
void alListeneri(ALenum p, ALint v);
void alListener3f(ALenum p, ALfloat a, ALfloat b, ALfloat c);
void alListenerfv(ALenum p, const ALfloat *v);
void alGetListenerf(ALenum p, ALfloat *v);
void alGetListener3f(ALenum p, ALfloat *a, ALfloat *b, ALfloat *c);
void alGetListenerfv(ALenum p, ALfloat *v);
void alDistanceModel(ALenum m);
void alDopplerFactor(ALfloat v);
void alDopplerVelocity(ALfloat v);
void alSpeedOfSound(ALfloat v);
void alEnable(ALenum cap);
void alDisable(ALenum cap);
ALboolean alIsEnabled(ALenum cap);
ALboolean alIsExtensionPresent(const ALchar *name);
ALenum alGetEnumValue(const ALchar *name);
const ALchar *alGetString(ALenum p);
void alGetInteger(ALenum p, ALint *v);
void alGetFloat(ALenum p, ALfloat *v);
void alGetBoolean(ALenum p, ALboolean *v);

ALCdevice *alcOpenDevice(const ALCchar *name);
ALCboolean alcCloseDevice(ALCdevice *d);
ALCcontext *alcCreateContext(ALCdevice *d, const ALCint *attr);
ALCboolean alcDestroyContext(ALCcontext *c);
ALCboolean alcMakeContextCurrent(ALCcontext *c);
ALCcontext *alcGetCurrentContext(void);
ALCdevice *alcGetContextsDevice(ALCcontext *c);
void alcProcessContext(ALCcontext *c);
void alcSuspendContext(ALCcontext *c);
ALCenum alcGetError(ALCdevice *d);
const ALCchar *alcGetString(ALCdevice *d, ALCenum p);
void alcGetIntegerv(ALCdevice *d, ALCenum p, ALCsizei size, ALCint *v);
ALCboolean alcIsExtensionPresent(ALCdevice *d, const ALCchar *name);
void *alcGetProcAddress(ALCdevice *d, const ALCchar *name);
