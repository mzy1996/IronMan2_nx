// zlib shim: raw inflate is performed by the host (zlib is available there, not in devkitARM).
#include <stdint.h>
#include <zlib.h>

#include "nx_syscalls.h"

int inflateInit2(z_stream *z, int windowBits) {
    if (!z) return -1;
    z->state = (void *)(intptr_t)windowBits;
    return Z_OK;
}

int inflate(z_stream *z, int flush) {
    (void)flush;
    if (!z) return -1;
    uint32_t out_len = z->avail_out;
    int wb = (int)(intptr_t)z->state;
    int r = (int)nx_sys6(NX_SYS_ZLIB, (uint32_t)z->next_out, (uint32_t)&out_len, (uint32_t)z->next_in,
                         z->avail_in, (uint32_t)wb, 0);
    z->total_out = out_len;
    z->avail_out -= out_len;
    return r == 0 ? Z_STREAM_END : -3;
}

int inflateEnd(z_stream *z) {
    (void)z;
    return Z_OK;
}

int uncompress(Bytef *dest, uLongf *destLen, const Bytef *source, uLong sourceLen) {
    z_stream z = {0};
    z.next_in = source;
    z.avail_in = (uInt)sourceLen;
    z.next_out = dest;
    z.avail_out = (uInt)*destLen;
    int r = inflateInit2(&z, 15);
    if (r != Z_OK) return r;
    r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    *destLen = z.total_out;
    return r == Z_STREAM_END ? Z_OK : -3;
}
