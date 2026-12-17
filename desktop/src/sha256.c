#include "sha256.h"

#include <stdio.h>
#include <string.h>

#define M32       0xffffffffUL
#define ROR(x, n) ((((x) >> (n)) | ((x) << (32 - (n)))) & M32)

static const unsigned long K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static void block(sha256_t *c, const unsigned char *p)
{
    unsigned long w[64], a, b, cc, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = ((unsigned long)p[4 * i] << 24) | ((unsigned long)p[4 * i + 1] << 16) |
               ((unsigned long)p[4 * i + 2] << 8) | (unsigned long)p[4 * i + 3];
    for (i = 16; i < 64; i++) {
        unsigned long s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        unsigned long s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = (w[i - 16] + s0 + w[i - 7] + s1) & M32;
    }
    a = c->h[0];
    b = c->h[1];
    cc = c->h[2];
    d = c->h[3];
    e = c->h[4];
    f = c->h[5];
    g = c->h[6];
    h = c->h[7];
    for (i = 0; i < 64; i++) {
        unsigned long S1 = ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25);
        unsigned long ch = (e & f) ^ (~e & g);
        unsigned long t1 = (h + S1 + (ch & M32) + K[i] + w[i]) & M32;
        unsigned long S0 = ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22);
        unsigned long mj = (a & b) ^ (a & cc) ^ (b & cc);
        unsigned long t2 = (S0 + mj) & M32;
        h = g;
        g = f;
        f = e;
        e = (d + t1) & M32;
        d = cc;
        cc = b;
        b = a;
        a = (t1 + t2) & M32;
    }
    c->h[0] = (c->h[0] + a) & M32;
    c->h[1] = (c->h[1] + b) & M32;
    c->h[2] = (c->h[2] + cc) & M32;
    c->h[3] = (c->h[3] + d) & M32;
    c->h[4] = (c->h[4] + e) & M32;
    c->h[5] = (c->h[5] + f) & M32;
    c->h[6] = (c->h[6] + g) & M32;
    c->h[7] = (c->h[7] + h) & M32;
}

void sha256_init(sha256_t *c)
{
    static const unsigned long iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(c->h, iv, sizeof iv);
    c->total = 0;
    c->fill = 0;
}

void sha256_update(sha256_t *c, const void *data, size_t n)
{
    const unsigned char *p = (const unsigned char *)data;
    c->total += n;
    while (n) {
        size_t k = 64 - c->fill < n ? 64 - c->fill : n;
        memcpy(c->buf + c->fill, p, k);
        c->fill += k;
        p += k;
        n -= k;
        if (c->fill == 64) {
            block(c, c->buf);
            c->fill = 0;
        }
    }
}

void sha256_final(sha256_t *c, unsigned char out[32])
{
    unsigned long long bits = c->total * 8;
    unsigned char pad[72];
    size_t padlen = (c->fill < 56 ? 56 : 120) - c->fill;
    int i;
    memset(pad, 0, sizeof pad);
    pad[0] = 0x80;
    for (i = 0; i < 8; i++)
        pad[padlen + i] = (unsigned char)(bits >> (56 - 8 * i));
    sha256_update(c, pad, padlen + 8);
    for (i = 0; i < 8; i++) {
        out[4 * i] = (unsigned char)(c->h[i] >> 24);
        out[4 * i + 1] = (unsigned char)(c->h[i] >> 16);
        out[4 * i + 2] = (unsigned char)(c->h[i] >> 8);
        out[4 * i + 3] = (unsigned char)c->h[i];
    }
}

static void to_hex(const unsigned char d[32], char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 32; i++) {
        hex[2 * i] = digits[d[i] >> 4];
        hex[2 * i + 1] = digits[d[i] & 15];
    }
    hex[64] = 0;
}

void sha256_hex(const void *data, size_t n, char hex[65])
{
    sha256_t c;
    unsigned char d[32];
    sha256_init(&c);
    sha256_update(&c, data, n);
    sha256_final(&c, d);
    to_hex(d, hex);
}

int sha256_file(const char *path, char hex[65])
{
    sha256_t c;
    unsigned char d[32], buf[1 << 15];
    size_t k;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    sha256_init(&c);
    while ((k = fread(buf, 1, sizeof buf, f)) > 0)
        sha256_update(&c, buf, k);
    if (ferror(f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    sha256_final(&c, d);
    to_hex(d, hex);
    return 0;
}
