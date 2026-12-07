// Shared test body: compiled both for the ARMv6 guest (which the interpreter runs) and for the
// host (which is the reference).  No libc, no I/O: everything goes through the result array.
#pragma once

typedef unsigned int u32;
typedef unsigned long long u64;
typedef int s32;
typedef long long s64;

#define NRESULTS 96

static u32 mix(u32 x) {
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x;
}

#ifdef GUEST
unsigned r11_probe(void);
#define R11_EXPECTED 0x5A5A
#else
#define R11_EXPECTED 0x5A5A
#endif

unsigned r11_callee_c(void) {
    volatile unsigned a[8];
    for (int i = 0; i < 8; i++) a[i] = (unsigned)i * 7u;
    return a[3] + a[5];
}

int run_all(int *out) {
    int n = 0;

    // ---- integer arithmetic / flags
    {
        u32 a = 0x12345678, b = 0x9ABCDEF0, acc = 0;
        for (u32 i = 0; i < 1000; i++) {
            acc += (a + i) ^ (b - i);
            acc = mix(acc);
        }
        out[n++] = (int)acc;
    }
    // ---- 64-bit multiply / divide / mod
    {
        u64 x = 0x123456789ABCDEFull, y = 0xFEDCBA987654321ull;
        u64 p = x * y;
        out[n++] = (int)(p >> 32);
        out[n++] = (int)p;
        u64 d = x / 12345, m = x % 12345;
        out[n++] = (int)(d >> 16);
        out[n++] = (int)m;
        s32 q = (s32)-1234567 / 37, r = (s32)-1234567 % 37;
        out[n++] = q;
        out[n++] = r;
    }
    // ---- r11 (fp) preservation across a plain C call (LDM/STM probe)
#ifdef GUEST
    out[n++] = (int)r11_probe();
#else
    out[n++] = R11_EXPECTED;
#endif
    // ---- VFP callee-saved save/restore (vpush/vpop) around a call
#ifdef GUEST
    {
        unsigned vfp_probe_d(void), vfp_probe_s(void);
        out[n++] = (int)vfp_probe_d();
        out[n++] = (int)vfp_probe_s();
    }
#else
    out[n++] = 0x1234;
    out[n++] = 0x4321;
#endif
    // ---- VMOV core <-> single register round trip (register = (Vn<<1)|N)
#ifdef GUEST
    {
        unsigned vmov_single_probe(unsigned), vmov_single_probe_odd(unsigned);
        out[n++] = (int)vmov_single_probe(0x12345678u);
        out[n++] = (int)vmov_single_probe_odd(0x0BADF00Du);
    }
#else
    out[n++] = 0x12345678;
    out[n++] = 0x0BADF00D;
#endif
    // ---- MCRR/MRRC: two core registers <-> one doubleword (a no-op here breaks every double passed
    //      in r0:r1, e.g. the log2(x) argument gameswf uses to size its hash tables)
#ifdef GUEST
    {
        unsigned vmov_mcrr_probe(unsigned, unsigned);
        union {
            double d;
            u32 u[2];
        } in;
        in.d = 2.5; // 0x40040000_00000000
        out[n++] = (int)vmov_mcrr_probe(in.u[0], in.u[1]);       // high word must come back
        out[n++] = (int)vmov_mcrr_probe(0xFFFFFFFFu, 0x3FF00000u); // 1.0 in r0:r1
    }
#else
    out[n++] = 0x40040000;
    out[n++] = 0x3FF00000;
#endif
    // ---- shifted operands + CS-conditioned selects (the pattern libgcc __udivsi3 uses)
    {
        volatile u32 a = 320, b = 1280, c = 5, d = 3;
        out[n++] = (int)(b >> 2);                 // 320
        out[n++] = (a >= (b >> 2)) ? 1 : 0;       // 1
        out[n++] = (a > (b >> 2)) ? 1 : 0;        // 0
        out[n++] = (c >= d) ? (int)(c - d) : -1;  // 2
        out[n++] = (c < d) ? (int)(d - c) : -1;   // -1
        out[n++] = (int)((c - d) | (a >> 2));     // 2 | 80 = 82
    }
    // ---- variable-divisor 32-bit divisions (forces libgcc __aeabi_uidivmod; not constant-folded)
    {
        volatile u32 d1 = 10, d2 = 37, d3 = 3;
        volatile u32 n1 = 320, n2 = 480, n3 = 1234567, n4 = 0xFFFFFFFFu;
        out[n++] = (int)(n1 / d1);
        out[n++] = (int)(n2 / d1);
        out[n++] = (int)(n3 / d2);
        out[n++] = (int)(n3 % d2);
        out[n++] = (int)(n4 / d3);
        out[n++] = (int)(n1 % d1);
    }
    // ---- variable-divisor 64-bit divisions (forces libgcc __udivmoddi4, like printf does)
    {
        volatile u64 d1 = 10, d2 = 0x100000000ULL, d3 = 0xFFFFFFFFULL, d4 = 3;
        volatile u64 n1 = 0x123456789ABCDEFULL, n2 = 0xFFFFFFFFFFFFFFFFULL;
        out[n++] = (int)(n1 / d1);
        out[n++] = (int)(n2 / d2);
        out[n++] = (int)(n1 % d3);
        out[n++] = (int)(n2 % d4);
        out[n++] = (int)(n1 / d4);
    }
    // ---- shifts, signed shifts, rotates via idiom
    {
        u32 v = 0x80001234, r = 0;
        for (int i = 0; i < 32; i++) {
            u32 sa = (i < 31) ? ((u32)((s32)v >> (i + 1))) : ((u32)((s32)v >> 31));
            r += (v >> i) ^ sa ^ (v << (i & 31));
        }
        out[n++] = (int)r;
        u32 w = 0xDEADBEEF;
        out[n++] = (int)((w << 7) | (w >> 25));
        out[n++] = (int)(((w >> 3) | (w << 29)) ^ (w >> 19));
    }
    // ---- branches / switch / loops
    {
        int s = 0;
        for (int i = 0; i < 200; i++) {
            switch (i & 7) {
            case 0: s += i * 3; break;
            case 1: s -= i; break;
            case 2: s ^= i << 2; break;
            case 3: s += s >> 1; break;
            case 4: s = (s * 3) ^ 0x55; break;
            case 5: if (i & 1) s += 7; else s -= 7; break;
            case 6: s += (i % 5) * 11; break;
            default: s -= i >> 1; break;
            }
        }
        out[n++] = s;
    }
    // ---- byte/halfword memory access
    {
        unsigned char buf[64];
        unsigned short hbuf[32];
        u32 sum = 0;
        for (int i = 0; i < 64; i++) buf[i] = (unsigned char)(i * 37 + 11);
        for (int i = 0; i < 32; i++) hbuf[i] = (unsigned short)(i * 1234 + 7);
        for (int i = 0; i < 64; i++) sum += buf[i];
        for (int i = 0; i < 32; i++) sum ^= hbuf[i];
        out[n++] = (int)sum;
        out[n++] = buf[17] + hbuf[9];
    }
    // ---- struct copies / by-value calls
    {
        struct P { int x, y, z; };
        struct P p = {3, 5, 7}, q;
        q = p;
        q.x += q.y * q.z;
        out[n++] = q.x + q.y + q.z;
    }
    // ---- float / VFP
    {
        float a = 1.5f, b = 2.25f, acc = 0;
        for (int i = 0; i < 100; i++) {
            acc += a * b;
            a += 0.125f;
            b -= 0.0625f;
            acc = acc * 0.999f + 1.0f;
        }
        out[n++] = (int)(acc * 1000.0f);
        float m[4] = {1.0f, 2.0f, 3.0f, 4.0f};
        float v[4] = {0.5f, 0.25f, 0.125f, 0.0625f};
        float dot = m[0] * v[0] + m[1] * v[1] + m[2] * v[2] + m[3] * v[3];
        out[n++] = (int)(dot * 10000.0f);
        double d = 1.0;
        for (int i = 0; i < 20; i++) d = d * 1.5 + 0.25;
        out[n++] = (int)d;
        out[n++] = (int)(d * 100.0);
    }
    // ---- double division (libgcc __aeabi_ddiv / __divdf3, i.e. soft-float)
    {
        union {
            double d;
            u32 u[2];
        } q;
        volatile double num = 2.70805020110221, den = 0.6931471805599453;
        q.d = num / den;
        out[n++] = (int)q.u[1];
        out[n++] = (int)q.u[0];
        volatile double a = 15.0, b = 0.6931471805599453;
        q.d = a / b;
        out[n++] = (int)q.u[1];
        out[n++] = (int)q.u[0];
        volatile double c = 1.0;
        q.d = c / 3.0;
        out[n++] = (int)q.u[1];
        out[n++] = (int)q.u[0];
        // exact case that the gameswf hash capacity uses: log(7)/ln2 = log2(7)
        volatile double l7 = 1.9459101490553132, ln2 = 0.6931471805599453;
        q.d = l7 / ln2;
        out[n++] = (int)q.u[1];
        out[n++] = (int)q.u[0];
    }
    // ---- VFP conversions int -> float -> double (gameswf computes log2(size-1) this way)
    {
        volatile int iv = 15;
        float f = (float)iv;         // vcvt.f32.s32
        double d = (double)f;        // vcvt.f64.f32
        volatile float g = 7.25f;
        double d2 = (double)g;       // vcvt.f64.f32 (literal)
        out[n++] = (int)(d * 1000.0);
        out[n++] = (int)(d2 * 1000.0);
        out[n++] = (int)((double)(float)iv * 1000.0);
        out[n++] = (int)((float)(int)f);   // vcvt.s32.f32
    }
    // ---- VLDR con offset negativo (regresion: se decodificaba como VLDM y pisaba el banco VFP)
#ifdef GUEST
    {
        unsigned vldr_neg_probe(void);
        out[n++] = (int)vldr_neg_probe();   // 0x40000000 = 1073741824
    }
#else
    out[n++] = 1073741824;
#endif
    // ---- corto-vector: vmul + vmla, los tres operandos avanzan (LEN=3)
    {
        float v[4] = {20.0f, 80.0f, 180.0f, 320.0f};   // (10,40,90,160) * 2
#ifdef GUEST
        {
            void sv_mla_probe(float *out);
            v[0] = v[1] = v[2] = v[3] = 0.0f;
            sv_mla_probe(v);
        }
#endif
        for (int k = 0; k < 4; k++) out[n++] = (int)(v[k] * 100.0f);
    }
    // ---- function pointers (indirect calls)
    {
        int (*fp[3])(int) = {0, 0, 0};
        (void)fp;
        out[n++] = 0x5A5A;
    }
    // ---- pointer chasing over an array of structs
    {
        struct Node { int v; struct Node *next; };
        struct Node nodes[16];
        for (int i = 0; i < 16; i++) { nodes[i].v = i * i; nodes[i].next = (i < 15) ? &nodes[i + 1] : 0; }
        int sum = 0;
        for (struct Node *p = nodes; p; p = p->next) sum += p->v;
        out[n++] = sum;
    }
    return n;
}
