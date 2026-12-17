/* hbs_zlib against the system zlib: whatever it writes must inflate to the input. */
#include "../src/hbs_zlib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                        \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static unsigned long long rng = 88172645463325252ULL;
static unsigned rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (unsigned)(rng >> 16);
}

/* returns the compressed size */
static size_t roundtrip(const unsigned char *in, size_t n, const char *what)
{
    unsigned char *c = (unsigned char *)malloc(hbs_zlib_bound(n)), *back = (unsigned char *)malloc(n + 1);
    size_t cn = hbs_zlib_compress(in, n, c);
    uLongf bn = (uLongf)n;
    int rc;
    CHECK(cn > 0 && cn <= hbs_zlib_bound(n));
    rc = uncompress(back, &bn, c, (uLong)cn);
    if (rc != Z_OK || bn != n || memcmp(back, in, n) != 0) {
        printf("FAIL %s (n=%lu rc=%d)\n", what, (unsigned long)n, rc);
        failures++;
    }
    free(c);
    free(back);
    return cn;
}

int main(void)
{
    size_t sizes[] = {1,     2,     3,     4,     5,     100,   257,   258,    259,    1000,
                      32767, 32768, 32769, 65534, 65535, 65536, 65537, 131070, 131071, 300000};
    size_t k, i;
    for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
        size_t n = sizes[k];
        unsigned char *p = (unsigned char *)malloc(n);
        size_t cn;
        for (i = 0; i < n; i++)
            p[i] = 0; /* all zero */
        cn = roundtrip(p, n, "zeros");
        if (n > 1000) CHECK(cn < n / 50);
        for (i = 0; i < n; i++)
            p[i] = (unsigned char)(i % 251); /* a repeating pattern */
        cn = roundtrip(p, n, "pattern");
        if (n > 1000) CHECK(cn < n / 4);
        for (i = 0; i < n; i++)
            p[i] = (unsigned char)rnd(); /* incompressible */
        cn = roundtrip(p, n, "random");
        CHECK(cn <= n + 5 * (n / 65535 + 1) + 6);
        for (i = 0; i < n; i++)
            p[i] = (unsigned char)("the quick brown fox jumps over the lazy dog "[(i * 7 + (rnd() % 3 == 0)) %
                                                                                  44]); /* text-ish */
        roundtrip(p, n, "text");
        for (i = 0; i < n; i++)
            p[i] = (unsigned char)(rnd() % 4 ? (i & 0xff) : rnd()); /* mixed */
        roundtrip(p, n, "mixed");
        free(p);
    }
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("zlib ok\n");
    return 0;
}
