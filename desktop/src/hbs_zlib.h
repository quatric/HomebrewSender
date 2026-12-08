/*
 * A small zlib-format (RFC 1950) compressor: LZ77 with fixed Huffman codes,
 * and stored blocks where that would not shrink the data. It needs no library,
 * so every build (Windows, cross-built Linux, Mac OS X 10.3) is self-contained;
 * the console inflates it with its own zlib like any other stream.
 */
#ifndef HBS_ZLIB_H
#define HBS_ZLIB_H

#include <stddef.h>

/* an upper bound on what hbs_zlib_compress writes for len input bytes */
size_t hbs_zlib_bound(size_t len);

/* Compresses in[0..len) into out (hbs_zlib_bound(len) bytes) and returns the
 * number of bytes written. len must be at least 1. */
size_t hbs_zlib_compress(const unsigned char *in, size_t len, unsigned char *out);

#endif
