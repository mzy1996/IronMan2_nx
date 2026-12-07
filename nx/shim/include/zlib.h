// Minimal zlib surface for the guest runtime (CgBI PNG decoding).  The actual inflate runs on the
// host through the NX_SYS_ZLIB syscall (one-shot, which is how cgbi.c uses it).
#pragma once

#include <stdint.h>
#include <stddef.h>

typedef unsigned char Bytef;
typedef unsigned int uInt;
typedef unsigned long uLong;
typedef unsigned long uLongf;

typedef struct z_stream_s {
    const Bytef *next_in;
    uInt avail_in;
    uLong total_in;
    Bytef *next_out;
    uInt avail_out;
    uLong total_out;
    const char *msg;
    void *state;
    void *zalloc;
    void *zfree;
    void *opaque;
    int data_type;
    uLong adler;
    uLong reserved;
} z_stream;

#define Z_OK 0
#define Z_STREAM_END 1
#define Z_FINISH 4

int inflateInit2(z_stream *z, int windowBits);
int inflate(z_stream *z, int flush);
int inflateEnd(z_stream *z);
int uncompress(Bytef *dest, uLongf *destLen, const Bytef *source, uLong sourceLen);
