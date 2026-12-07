// Self-test for nx_inflate_raw (host build only).
//
//   ./inflate_test                 -> built-in stored-block case
//   ./inflate_test raw.bin plain   -> decode a raw-deflate file and compare with the expected bytes
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nx_inflate_raw(void *dst, uint32_t *dst_len, const void *src, uint32_t src_len);

static const char *k_sample =
    "Iron Man 2 deflate self-test. 0123456789 abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ "
    "0123456789 abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789 abcdefghij";

static uint8_t *slurp(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = (uint8_t *)malloc((size_t)n ? (size_t)n : 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    if (p) *len = (size_t)n;
    return p;
}

int main(int argc, char **argv) {
    if (argc >= 3) { // file mode: raw deflate + expected plain
        size_t rawlen = 0, plainlen = 0;
        uint8_t *raw = slurp(argv[1], &rawlen);
        uint8_t *plain = slurp(argv[2], &plainlen);
        if (!raw || !plain) {
            printf("no se pudo leer la entrada\n");
            return 2;
        }
        uint8_t *out = (uint8_t *)malloc(plainlen + 4096);
        uint32_t outlen = (uint32_t)(plainlen + 4096);
        int r = nx_inflate_raw(out, &outlen, raw, (uint32_t)rawlen);
        int ok = (r == 0 && outlen == plainlen && !memcmp(out, plain, plainlen));
        printf("%-28s rc=%d out=%u esperado=%u %s\n", argv[1], r, outlen, (unsigned)plainlen, ok ? "OK" : "FAIL");
        return ok ? 0 : 1;
    }

    // Built-in: a stored (type 0) raw deflate block, which exercises the bit reader + stored path.
    size_t n = strlen(k_sample);
    uint8_t stream[512];
    size_t p = 0;
    stream[p++] = 0x01;
    stream[p++] = (uint8_t)(n & 0xFF);
    stream[p++] = (uint8_t)(n >> 8);
    stream[p++] = (uint8_t)(~n & 0xFF);
    stream[p++] = (uint8_t)((~n >> 8) & 0xFF);
    memcpy(stream + p, k_sample, n);
    p += n;

    uint8_t out[512];
    uint32_t outlen = sizeof(out);
    int r = nx_inflate_raw(out, &outlen, stream, (uint32_t)p);
    int ok = (r == 0 && outlen == n && !memcmp(out, k_sample, n));
    printf("stored: rc=%d len=%u %s\n", r, outlen, ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
