// Own __udivmoddi4: libgcc's implementation spins forever when the divisor is 0 (which is what the
// porting session observed inside guest printf).  This one logs the condition and returns 0, and
// otherwise performs the same restoring division in a bounded 64-iteration loop.
#include <stdint.h>

void nx_guest_log(int level, const char *s);

static void log_hex(const char *tag, uint64_t v) {
    char b[64];
    int i = 0;
    while (*tag && i < 24) b[i++] = *tag++;
    for (int s = 60; s >= 0; s -= 4) {
        int d = (int)((v >> s) & 0xF);
        b[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    b[i] = 0;
    nx_guest_log(3, b);
}

uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem) {
    if (d == 0) {
        log_hex("DIV0 n=", n);
        if (rem) *rem = 0;
        return 0;
    }
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        int carry = (int)(r >> 63);          // 65th bit of the remainder before shifting
        r = (r << 1) | ((n >> i) & 1u);
        if (carry || r >= d) {
            r -= d;
            q |= 1ull << i;
        }
    }
    if (rem) *rem = r;
    return q;
}
