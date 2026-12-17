#include "hbs_zlib.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK     65535u /* input bytes per block (the stored block limit) */
#define WINDOW    32768u
#define HASH_BITS 15
#define MAX_CHAIN 12
#define MIN_MATCH 3
#define MAX_MATCH 258

size_t hbs_zlib_bound(size_t len)
{
    /* a stored block adds 5 bytes per 65535; plus the 2 byte header, 4 byte checksum and slack */
    return len + 5 * (len / BLOCK + 1) + 6 + 16;
}

static const uint16_t len_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                      2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
                                       33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
                                       1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static int len_code(int len)
{
    int c = 28;
    while (len_base[c] > len)
        c--;
    return c;
}

static int dist_code(int dist)
{
    int c = 29;
    while (dist_base[c] > dist)
        c--;
    return c;
}

typedef struct {
    unsigned char *out;
    size_t n;
    uint32_t buf;
    int cnt;
} bits_t;

static void put_bits(bits_t *b, uint32_t v, int n)
{
    b->buf |= v << b->cnt;
    b->cnt += n;
    while (b->cnt >= 8) {
        b->out[b->n++] = (unsigned char)(b->buf & 0xff);
        b->buf >>= 8;
        b->cnt -= 8;
    }
}

static uint32_t reverse(uint32_t code, int len)
{
    uint32_t r = 0;
    while (len--) {
        r = (r << 1) | (code & 1);
        code >>= 1;
    }
    return r;
}

/* the fixed literal/length code of RFC 1951, packed most significant bit first */
static void put_litlen(bits_t *b, int sym)
{
    if (sym < 144)
        put_bits(b, reverse(0x30u + (uint32_t)sym, 8), 8);
    else if (sym < 256)
        put_bits(b, reverse(0x190u + (uint32_t)(sym - 144), 9), 9);
    else if (sym < 280)
        put_bits(b, reverse((uint32_t)(sym - 256), 7), 7);
    else
        put_bits(b, reverse(0xc0u + (uint32_t)(sym - 280), 8), 8);
}

static int litlen_bits(int sym)
{
    return sym < 144 ? 8 : sym < 256 ? 9 : sym < 280 ? 7 : 8;
}

typedef struct {
    uint16_t len; /* 0 for a literal */
    uint16_t val; /* the byte, or the distance */
} token_t;

static uint32_t adler32(const unsigned char *p, size_t n)
{
    uint32_t a = 1, b = 0;
    while (n) {
        size_t k = n < 5552 ? n : 5552;
        n -= k;
        while (k--) {
            a += *p++;
            b += a;
        }
        a %= 65521u;
        b %= 65521u;
    }
    return (b << 16) | a;
}

static uint32_t hash3(const unsigned char *p)
{
    return (((uint32_t)p[0] << 10) ^ ((uint32_t)p[1] << 5) ^ (uint32_t)p[2]) & ((1u << HASH_BITS) - 1);
}

size_t hbs_zlib_compress(const unsigned char *in, size_t len, unsigned char *out)
{
    bits_t b;
    int32_t *head, *prev;
    token_t *tok;
    size_t pos = 0, i;

    b.out = out;
    b.n = 0;
    b.buf = 0;
    b.cnt = 0;
    out[b.n++] = 0x78; /* deflate, 32K window */
    out[b.n++] = 0x01; /* no preset dictionary, fastest; 0x7801 is a multiple of 31 */

    head = (int32_t *)malloc(sizeof(int32_t) << HASH_BITS);
    prev = (int32_t *)malloc(sizeof(int32_t) * WINDOW);
    tok = (token_t *)malloc(sizeof(token_t) * BLOCK);
    if (!head || !prev || !tok) {
        free(head);
        free(prev);
        free(tok);
        return 0;
    }
    for (i = 0; i < (1u << HASH_BITS); i++)
        head[i] = -1;
    for (i = 0; i < WINDOW; i++)
        prev[i] = -1;

    while (pos < len) {
        size_t end = pos + BLOCK < len ? pos + BLOCK : len;
        size_t start = pos, ntok = 0, p = pos;
        unsigned long bitcount = 3 + 7; /* block header and the end of block code */
        int final = end == len;

        /* tokens for in[start..end) */
        while (p < end) {
            int best = 0, bestd = 0;
            if (end - p >= MIN_MATCH) {
                uint32_t h = hash3(in + p);
                int32_t cand = head[h];
                int chain = MAX_CHAIN;
                size_t maxl = end - p < MAX_MATCH ? end - p : MAX_MATCH;
                while (cand >= 0 && chain-- > 0 && p - (size_t)cand <= WINDOW) {
                    size_t l = 0;
                    const unsigned char *a = in + cand, *c = in + p;
                    while (l < maxl && a[l] == c[l])
                        l++;
                    if ((int)l > best) {
                        best = (int)l;
                        bestd = (int)(p - (size_t)cand);
                        if (l == maxl) break;
                    }
                    {
                        int32_t nx = prev[(size_t)cand & (WINDOW - 1)];
                        if (nx >= cand) break;
                        cand = nx;
                    }
                }
                prev[p & (WINDOW - 1)] = head[h];
                head[h] = (int32_t)p;
            }
            if (best >= MIN_MATCH) {
                int lc = len_code(best), dc = dist_code(bestd);
                tok[ntok].len = (uint16_t)best;
                tok[ntok].val = (uint16_t)bestd;
                ntok++;
                bitcount += (unsigned long)(litlen_bits(257 + lc) + len_extra[lc] + 5 + dist_extra[dc]);
                /* the bytes inside the match are findable too */
                {
                    int k;
                    for (k = 1; k < best; k++) {
                        size_t q = p + (size_t)k;
                        if (end - q >= MIN_MATCH) {
                            uint32_t h = hash3(in + q);
                            prev[q & (WINDOW - 1)] = head[h];
                            head[h] = (int32_t)q;
                        }
                    }
                }
                p += (size_t)best;
            } else {
                tok[ntok].len = 0;
                tok[ntok].val = in[p];
                ntok++;
                bitcount += (unsigned long)litlen_bits(in[p]);
                p++;
            }
        }

        if ((bitcount + 7) / 8 < (unsigned long)(end - start) + 5) {
            /* a fixed Huffman block */
            put_bits(&b, (uint32_t) final, 1);
            put_bits(&b, 1, 2);
            for (i = 0; i < ntok; i++) {
                if (tok[i].len == 0) {
                    put_litlen(&b, tok[i].val);
                } else {
                    int lc = len_code(tok[i].len), dc = dist_code(tok[i].val);
                    put_litlen(&b, 257 + lc);
                    if (len_extra[lc]) put_bits(&b, (uint32_t)(tok[i].len - len_base[lc]), len_extra[lc]);
                    put_bits(&b, reverse((uint32_t)dc, 5), 5);
                    if (dist_extra[dc]) put_bits(&b, (uint32_t)(tok[i].val - dist_base[dc]), dist_extra[dc]);
                }
            }
            put_litlen(&b, 256);
        } else {
            /* a stored block */
            size_t n = end - start;
            put_bits(&b, (uint32_t) final, 1);
            put_bits(&b, 0, 2);
            if (b.cnt) put_bits(&b, 0, 8 - b.cnt); /* to the byte boundary */
            b.out[b.n++] = (unsigned char)(n & 0xff);
            b.out[b.n++] = (unsigned char)(n >> 8);
            b.out[b.n++] = (unsigned char)(~n & 0xff);
            b.out[b.n++] = (unsigned char)((~n >> 8) & 0xff);
            memcpy(b.out + b.n, in + start, n);
            b.n += n;
        }
        pos = end;
    }
    if (b.cnt) put_bits(&b, 0, 8 - b.cnt);
    {
        uint32_t a = adler32(in, len);
        b.out[b.n++] = (unsigned char)(a >> 24);
        b.out[b.n++] = (unsigned char)(a >> 16);
        b.out[b.n++] = (unsigned char)(a >> 8);
        b.out[b.n++] = (unsigned char)a;
    }
    free(head);
    free(prev);
    free(tok);
    return b.n;
}
