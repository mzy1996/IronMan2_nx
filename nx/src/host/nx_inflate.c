// Minimal raw-deflate (RFC 1951) decompressor for the host harness.
//
// The guest runtime decodes iOS "CgBI" PNGs itself (src/source/cgbi.c) but asks the host for the
// deflate step through NX_SYS_ZLIB, because devkitARM has no zlib.  The host test used to answer -1
// ("zlib is optional"), which left every CgBI texture undecoded; this file implements enough of
// inflate (stored / fixed / dynamic Huffman blocks) to decode them.
//
// It is a straightforward canonical-Huffman decoder: no sliding-window tricks, the caller supplies the
// whole output buffer, and a negative windowBits (raw deflate) is accepted like zlib does.
#include <stdint.h>
#include <string.h>

#include "nx_host.h"

// ---------------------------------------------------------------- bit reader
typedef struct {
    const uint8_t *in;
    uint32_t len, pos;
    uint32_t bitbuf;
    int bitcnt;
} bits;

static int need_bits(bits *b, int n) {
    while (b->bitcnt < n) {
        if (b->pos >= b->len) return 0;
        b->bitbuf |= (uint32_t)b->in[b->pos++] << b->bitcnt;
        b->bitcnt += 8;
    }
    return 1;
}

static uint32_t get_bits(bits *b, int n) {
    if (n == 0) return 0;
    if (!need_bits(b, n)) return 0;
    uint32_t v = b->bitbuf & ((1u << n) - 1u);
    b->bitbuf >>= n;
    b->bitcnt -= n;
    return v;
}

// ---------------------------------------------------------------- canonical Huffman
#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define FIXLCODES 288

typedef struct {
    uint16_t count[MAXBITS + 1]; // number of codes of each length
    uint16_t symbol[FIXLCODES];  // symbols ordered by code
} huffman;

static int huff_build(huffman *h, const uint16_t *length, int n) {
    memset(h->count, 0, sizeof(h->count));
    for (int i = 0; i < n; i++) h->count[length[i]]++;
    if (h->count[0] == n) return 0; // no codes: valid (empty)
    int left = 1;
    for (int len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return -1; // over-subscribed
    }
    uint16_t offs[MAXBITS + 1];
    offs[1] = 0;
    for (int len = 1; len < MAXBITS; len++) offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (length[i]) h->symbol[offs[length[i]]++] = (uint16_t)i;
    return left; // >0: incomplete
}

static int huff_decode(bits *b, const huffman *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= MAXBITS; len++) {
        if (!need_bits(b, 1)) return -1;
        code |= (int)get_bits(b, 1);
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

// ---------------------------------------------------------------- block decoders
static const uint16_t len_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint16_t len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                       2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,   25,
                                       33,   49,   65,   97,   129,  193,   257,   385,   513,  769,
                                       1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint16_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static int codes(bits *b, const huffman *lencode, const huffman *distcode, uint8_t *out, uint32_t outcap,
                 uint32_t *outpos) {
    for (;;) {
        int sym = huff_decode(b, lencode);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (*outpos >= outcap) return -1;
            out[(*outpos)++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            uint32_t len = len_base[sym] + get_bits(b, len_extra[sym]);
            int dsym = huff_decode(b, distcode);
            if (dsym < 0 || dsym >= 30) return -1;
            uint32_t dist = dist_base[dsym] + get_bits(b, dist_extra[dsym]);
            if (dist > *outpos) return -1;
            if (*outpos + len > outcap) return -1;
            for (uint32_t i = 0; i < len; i++) {
                out[*outpos] = out[*outpos - dist];
                (*outpos)++;
            }
        }
    }
}

static int stored(bits *b, uint8_t *out, uint32_t outcap, uint32_t *outpos) {
    b->bitbuf = 0;
    b->bitcnt = 0; // discard to byte boundary
    if (b->pos + 4 > b->len) return -1;
    uint32_t len = b->in[b->pos] | ((uint32_t)b->in[b->pos + 1] << 8);
    uint32_t nlen = b->in[b->pos + 2] | ((uint32_t)b->in[b->pos + 3] << 8);
    b->pos += 4;
    if ((len ^ 0xFFFFu) != nlen) return -1;
    if (b->pos + len > b->len || *outpos + len > outcap) return -1;
    memcpy(out + *outpos, b->in + b->pos, len);
    b->pos += len;
    *outpos += len;
    return 0;
}

static int fixed(bits *b, uint8_t *out, uint32_t outcap, uint32_t *outpos) {
    static huffman lencode, distcode;
    static int built;
    if (!built) {
        uint16_t lengths[FIXLCODES];
        int i = 0;
        for (; i < 144; i++) lengths[i] = 8;
        for (; i < 256; i++) lengths[i] = 9;
        for (; i < 280; i++) lengths[i] = 7;
        for (; i < FIXLCODES; i++) lengths[i] = 8;
        huff_build(&lencode, lengths, FIXLCODES);
        for (i = 0; i < MAXDCODES; i++) lengths[i] = 5;
        huff_build(&distcode, lengths, MAXDCODES);
        built = 1;
    }
    return codes(b, &lencode, &distcode, out, outcap, outpos);
}

static int dynamic(bits *b, uint8_t *out, uint32_t outcap, uint32_t *outpos) {
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint16_t lengths[MAXLCODES + MAXDCODES];
    huffman lencode, distcode;
    int nlen = (int)get_bits(b, 5) + 257;
    int ndist = (int)get_bits(b, 5) + 1;
    int ncode = (int)get_bits(b, 4) + 4;
    if (nlen > MAXLCODES || ndist > MAXDCODES) return -1;
    memset(lengths, 0, sizeof(lengths));
    for (int i = 0; i < ncode; i++) lengths[order[i]] = (uint16_t)get_bits(b, 3);
    if (huff_build(&lencode, lengths, 19) != 0) return -1;
    int index = 0;
    while (index < nlen + ndist) {
        int sym = huff_decode(b, &lencode);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[index++] = (uint16_t)sym;
        } else {
            int len = 0, rep;
            if (sym == 16) {
                if (index == 0) return -1;
                len = lengths[index - 1];
                rep = 3 + (int)get_bits(b, 2);
            } else if (sym == 17) {
                rep = 3 + (int)get_bits(b, 3);
            } else {
                rep = 11 + (int)get_bits(b, 7);
            }
            if (index + rep > nlen + ndist) return -1;
            while (rep--) lengths[index++] = (uint16_t)len;
        }
    }
    if (lengths[256] == 0) return -1;
    int err = huff_build(&lencode, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lencode.count[0] != 1)) return -1;
    err = huff_build(&distcode, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - distcode.count[0] != 1)) return -1;
    return codes(b, &lencode, &distcode, out, outcap, outpos);
}

// ---------------------------------------------------------------- entry point
// Returns 0 on success (like zlib's Z_OK / Z_STREAM_END for a complete stream).
int nx_inflate_raw(void *dst, uint32_t *dst_len, const void *src, uint32_t src_len) {
    bits b;
    uint32_t outpos = 0, outcap = *dst_len;
    int last = 0, rc = 0;

    b.in = (const uint8_t *)src;
    b.len = src_len;
    b.pos = 0;
    b.bitbuf = 0;
    b.bitcnt = 0;

    do {
        last = (int)get_bits(&b, 1);
        int type = (int)get_bits(&b, 2);
        if (type == 0) rc = stored(&b, (uint8_t *)dst, outcap, &outpos);
        else if (type == 1) rc = fixed(&b, (uint8_t *)dst, outcap, &outpos);
        else if (type == 2) rc = dynamic(&b, (uint8_t *)dst, outcap, &outpos);
        else rc = -1;
        if (rc != 0) break;
    } while (!last);

    *dst_len = outpos;
    return rc == 0 ? 0 : -1;
}
