/* SHA-256 (FIPS 180-4), for checking downloads against a release's SHA256SUMS.txt */
#ifndef SHA256_H
#define SHA256_H

#include <stddef.h>

typedef struct {
    unsigned long h[8]; /* 32 bit values in unsigned long, so it works on any word size */
    unsigned char buf[64];
    unsigned long long total;
    size_t fill;
} sha256_t;

void sha256_init(sha256_t *c);
void sha256_update(sha256_t *c, const void *data, size_t n);
void sha256_final(sha256_t *c, unsigned char out[32]);
/* the digest of a file as 64 lowercase hex digits; 0 on success, -1 if it can't be read */
int sha256_file(const char *path, char hex[65]);
/* the digest of a buffer, as hex */
void sha256_hex(const void *data, size_t n, char hex[65]);

#endif
