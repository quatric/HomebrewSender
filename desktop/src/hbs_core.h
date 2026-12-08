/*
 * Homebrew Sender, protocol core: wiiload (Wii, Wii U) and the netloader that
 * 3dslink (3DS) and nxlink (Switch) share, plus connecting and scanning.
 *
 * Plain C over BSD sockets and zlib, so the same code builds for Mac OS X 10.3
 * on PowerPC and is tested natively (tests/test_core.c).
 */
#ifndef HBS_CORE_H
#define HBS_CORE_H

#include <stddef.h>

#define HBS_ERRLEN 160

/* called with the fraction (0..1) of the transfer written so far */
typedef void (*hbs_progress_fn)(double fraction, void *ctx);

/* Connects to host:port (host is an address or a name), 10 second limit.
 * Returns a socket, or -1 with a message in err. */
int hbs_connect(const char *host, int port, char *err, size_t errlen);

/* wiiload 0.5. 0 on success, else -1 with a message in err. The socket is
 * left open; the caller closes it. */
int hbs_send_wiiload(int fd, const unsigned char *data, size_t len, const char *name, const char *args,
                     hbs_progress_fn progress, void *ctx, char *err, size_t errlen);

/* netloader: is_3ds adds the sdmc:/3ds/<name> argv[0] that 3dslink sends. */
int hbs_send_netloader(int fd, const unsigned char *data, size_t len, const char *name, const char *args,
                       int is_3ds, hbs_progress_fn progress, void *ctx, char *err, size_t errlen);

/* Connect, send the file (proto: 0 wiiload, 1 3dslink, 2 nxlink) and close: what every GUI's Send does. */
int hbs_send(const char *host, int port, int proto, const unsigned char *data, size_t len, const char *name,
             const char *args, hbs_progress_fn progress, void *ctx, char *err, size_t errlen);

/* The nearest host on this computer's /24 with `port` open. 0 and its
 * address in found, or -1 if nothing answered (or there is no network). */
int hbs_scan(int port, char *found, size_t foundlen);

#endif
