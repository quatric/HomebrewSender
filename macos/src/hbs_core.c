#include "hbs_core.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static void set_err(char *err, size_t errlen, const char *fmt, const char *a)
{
    if (err && errlen)
        snprintf(err, errlen, fmt, a ? a : "");
}

static void put_le32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
    p[2] = (unsigned char)((v >> 16) & 0xff);
    p[3] = (unsigned char)((v >> 24) & 0xff);
}

static void put_be32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)((v >> 24) & 0xff);
    p[1] = (unsigned char)((v >> 16) & 0xff);
    p[2] = (unsigned char)((v >> 8) & 0xff);
    p[3] = (unsigned char)(v & 0xff);
}

/* ---- connecting ---- */

static void timeout_opts(int fd, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (void *)&tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (void *)&tv, sizeof tv);
}

static void set_nonblocking(int fd, int on)
{
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

/* connect with a time limit; 0 on success, else errno */
static int connect_timeout(int fd, const struct sockaddr *sa, socklen_t sl, int ms)
{
    int r;
    fd_set w;
    struct timeval tv;
    int soerr = 0;
    socklen_t el = sizeof soerr;

    set_nonblocking(fd, 1);
    r = connect(fd, sa, sl);
    if (r != 0 && errno != EINPROGRESS)
        return errno;
    if (r != 0) {
        FD_ZERO(&w);
        FD_SET(fd, &w);
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        r = select(fd + 1, NULL, &w, NULL, &tv);
        if (r == 0)
            return ETIMEDOUT;
        if (r < 0)
            return errno;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (void *)&soerr, &el) != 0)
            return errno;
        if (soerr)
            return soerr;
    }
    set_nonblocking(fd, 0);
    return 0;
}

int hbs_connect(const char *host, int port, char *err, size_t errlen)
{
    struct addrinfo hints, *res, *ai;
    char portstr[16];
    int fd = -1, e = 0;

    if (!host || !*host) {
        set_err(err, errlen, "%s", "Enter the console's IP address.");
        return -1;
    }
    if (port < 1 || port > 65535) {
        set_err(err, errlen, "%s", "Enter a port from 1 to 65535.");
        return -1;
    }
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portstr, sizeof portstr, "%d", port);
    if (getaddrinfo(host, portstr, &hints, &res) != 0) {
        set_err(err, errlen, "%s", "Connection failed: can't find that address.");
        return -1;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            e = errno;
            continue;
        }
        e = connect_timeout(fd, ai->ai_addr, ai->ai_addrlen, 10000);
        if (e == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        char why[100];
        snprintf(why, sizeof why, "Connection failed: %s.",
                 e == ETIMEDOUT ? "timed out" : e == ECONNREFUSED ? "connection refused" : strerror(e));
        set_err(err, errlen, "%s", why);
        return -1;
    }
    {
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (void *)&one, sizeof one);
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, (void *)&one, sizeof one);
#endif
    }
    timeout_opts(fd, 30);
    return fd;
}

/* ---- I/O ---- */

static int send_all(int fd, const unsigned char *p, size_t n)
{
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return errno;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int recv_all(int fd, unsigned char *p, size_t n)
{
    while (n) {
        ssize_t r = recv(fd, p, n, 0);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return errno;
        }
        if (r == 0)
            return ECONNRESET;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static void io_error(char *err, size_t errlen, int e, int reading)
{
    if (reading && (e == EAGAIN || e == EWOULDBLOCK || e == ECONNRESET || e == ETIMEDOUT))
        set_err(err, errlen, "%s", "No response from the console.");
    else
        set_err(err, errlen, "Sending failed: %s.", strerror(e));
}

/* zlib stream of data (RFC 1950), as compress2 makes it in devkitPro's wiiload */
static unsigned char *pack(const unsigned char *data, size_t len, unsigned long *outlen, char *err, size_t errlen)
{
    /* an upper bound for the stream (compressBound needs a newer zlib than Mac OS X 10.3 has) */
    unsigned long cap = (unsigned long)len + (unsigned long)(len / 100) + 64;
    unsigned char *out = (unsigned char *)malloc(cap ? cap : 1);
    if (!out) {
        set_err(err, errlen, "%s", "Out of memory.");
        return NULL;
    }
    *outlen = 0;
    if (len) {
        if (compress2(out, &cap, data, (uLong)len, Z_DEFAULT_COMPRESSION) != Z_OK) {
            free(out);
            set_err(err, errlen, "%s", "Compression failed.");
            return NULL;
        }
        *outlen = cap;
    }
    return out;
}

/* appends "arg\0" for each space separated word in s; returns the new length */
static size_t add_args(unsigned char *buf, size_t n, const char *s)
{
    while (*s) {
        size_t l;
        while (*s == ' ')
            s++;
        l = 0;
        while (s[l] && s[l] != ' ')
            l++;
        if (!l)
            break;
        memcpy(buf + n, s, l);
        n += l;
        buf[n++] = 0;
        s += l;
    }
    return n;
}

/* ---- wiiload ---- */

int hbs_send_wiiload(int fd, const unsigned char *data, size_t len, const char *name, const char *args,
                     hbs_progress_fn progress, void *ctx, char *err, size_t errlen)
{
    unsigned char head[16];
    unsigned char *argbuf = NULL, *packed;
    unsigned long plen;
    size_t alen, total, done = 0, off;
    int e;

    if (len > 0xffffffffUL) {
        set_err(err, errlen, "%s", "That file is too large.");
        return -1;
    }
    argbuf = (unsigned char *)malloc(strlen(name) + 1 + strlen(args) * 2 + 2);
    if (!argbuf) {
        set_err(err, errlen, "%s", "Out of memory.");
        return -1;
    }
    alen = strlen(name);
    memcpy(argbuf, name, alen);
    argbuf[alen++] = 0;
    alen = add_args(argbuf, alen, args);
    /* the header's length field is 16 bits; a longer buffer would desync the stream */
    if (alen > 0xffff) {
        free(argbuf);
        set_err(err, errlen, "%s", "The arguments are too long (65535 bytes at most).");
        return -1;
    }
    packed = pack(data, len, &plen, err, errlen);
    if (!packed) {
        free(argbuf);
        return -1;
    }
    memcpy(head, "HAXX", 4);
    head[4] = 0;
    head[5] = 5; /* protocol 0.5 */
    head[6] = (unsigned char)(alen >> 8);
    head[7] = (unsigned char)(alen & 0xff);
    put_be32(head + 8, plen);
    put_be32(head + 12, (unsigned long)len);

    total = sizeof head + plen + alen;
    e = send_all(fd, head, sizeof head);
    done = sizeof head;
    for (off = 0; !e && off < plen;) {
        size_t c = plen - off > 65536 ? 65536 : plen - off;
        e = send_all(fd, packed + off, c);
        off += c;
        done += c;
        if (!e && progress)
            progress((double)done / (double)total, ctx);
    }
    if (!e)
        e = send_all(fd, argbuf, alen);
    free(packed);
    free(argbuf);
    if (e) {
        io_error(err, errlen, e, 0);
        return -1;
    }
    if (progress)
        progress(1.0, ctx);
    shutdown(fd, SHUT_WR);
    return 0;
}

/* ---- netloader (3dslink, nxlink) ---- */

int hbs_send_netloader(int fd, const unsigned char *data, size_t len, const char *name, const char *args,
                       int is_3ds, hbs_progress_fn progress, void *ctx, char *err, size_t errlen)
{
    unsigned char word[4];
    unsigned char *head, *packed, *argv;
    unsigned long plen;
    size_t nlen = strlen(name), off, alen;
    long st;
    int e;

    if (len > 0x7fffffffUL) {
        set_err(err, errlen, "%s", "That file is too large.");
        return -1;
    }
    packed = pack(data, len, &plen, err, errlen);
    if (!packed)
        return -1;
    head = (unsigned char *)malloc(nlen + 8);
    if (!head) {
        free(packed);
        set_err(err, errlen, "%s", "Out of memory.");
        return -1;
    }
    put_le32(head, (unsigned long)nlen);
    memcpy(head + 4, name, nlen);
    put_le32(head + 4 + nlen, (unsigned long)len);
    e = send_all(fd, head, nlen + 8);
    free(head);
    if (e) {
        free(packed);
        io_error(err, errlen, e, 0);
        return -1;
    }

    if ((e = recv_all(fd, word, 4)) != 0) {
        free(packed);
        io_error(err, errlen, e, 1);
        return -1;
    }
    st = (int32_t)((uint32_t)word[0] | ((uint32_t)word[1] << 8) | ((uint32_t)word[2] << 16) | ((uint32_t)word[3] << 24));
    if (st != 0) {
        char why[100];
        const char *r = st == -1 ? "the console couldn't create the file"
                      : st == -2 ? "the console has insufficient space"
                      : st == -3 ? "the console has insufficient memory" : NULL;
        if (r)
            snprintf(why, sizeof why, "Rejected: %s.", r);
        else
            snprintf(why, sizeof why, "Rejected: error code %ld.", st);
        free(packed);
        set_err(err, errlen, "%s", why);
        return -1;
    }

    for (off = 0; off < plen;) {
        size_t c = plen - off > 16384 ? 16384 : plen - off;
        put_le32(word, (unsigned long)c);
        if ((e = send_all(fd, word, 4)) != 0 || (e = send_all(fd, packed + off, c)) != 0)
            break;
        off += c;
        if (progress)
            progress((double)off / (double)plen, ctx);
    }
    free(packed);
    if (e) {
        io_error(err, errlen, e, 0);
        return -1;
    }
    if (progress)
        progress(1.0, ctx);

    /* the console unpacks and writes the file, then answers: allow it a minute */
    timeout_opts(fd, 60);
    if ((e = recv_all(fd, word, 4)) != 0) {
        io_error(err, errlen, e, 1);
        return -1;
    }

    argv = (unsigned char *)malloc(strlen(name) + 16 + strlen(args) * 2 + 2);
    if (!argv) {
        set_err(err, errlen, "%s", "Out of memory.");
        return -1;
    }
    alen = 0;
    if (is_3ds) {
        memcpy(argv, "sdmc:/3ds/", 10);
        alen = 10;
        memcpy(argv + alen, name, nlen);
        alen += nlen;
        argv[alen++] = 0;
    }
    alen = add_args(argv, alen, args);
    put_le32(word, (unsigned long)alen);
    e = send_all(fd, word, 4);
    if (!e)
        e = send_all(fd, argv, alen);
    free(argv);
    if (e) {
        io_error(err, errlen, e, 0);
        return -1;
    }
    return 0;
}

/* ---- scanning ---- */

static int local_ipv4(struct in_addr *out)
{
    static const char *probes[] = { "10.255.255.255", "192.168.255.255", "8.8.8.8" };
    size_t i;
    for (i = 0; i < sizeof probes / sizeof probes[0]; i++) {
        struct sockaddr_in to, me;
        socklen_t ml = sizeof me;
        int s = socket(AF_INET, SOCK_DGRAM, 0);
        if (s < 0)
            return -1;
        memset(&to, 0, sizeof to);
        to.sin_family = AF_INET;
        to.sin_port = htons(1);
        inet_pton(AF_INET, probes[i], &to.sin_addr); /* no packet is sent; this only picks a route */
        if (connect(s, (struct sockaddr *)&to, sizeof to) == 0 && getsockname(s, (struct sockaddr *)&me, &ml) == 0
            && me.sin_addr.s_addr != 0) {
            *out = me.sin_addr;
            close(s);
            return 0;
        }
        close(s);
    }
    return -1;
}

struct scan_state {
    pthread_mutex_t lock;
    unsigned char hosts[254];
    int nhosts, next, done;
    unsigned char base[3];
    int port;
    char found[24];
};

static void *scan_worker(void *arg)
{
    struct scan_state *st = (struct scan_state *)arg;
    for (;;) {
        struct sockaddr_in sa;
        char ip[24];
        int i, fd, ok;
        pthread_mutex_lock(&st->lock);
        i = st->next < st->nhosts && !st->done ? st->next++ : -1;
        pthread_mutex_unlock(&st->lock);
        if (i < 0)
            return NULL;
        snprintf(ip, sizeof ip, "%d.%d.%d.%d", st->base[0], st->base[1], st->base[2], st->hosts[i]);
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            continue;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_port = htons((unsigned short)st->port);
        inet_pton(AF_INET, ip, &sa.sin_addr);
        ok = connect_timeout(fd, (struct sockaddr *)&sa, sizeof sa, 800) == 0;
        close(fd);
        if (ok) {
            pthread_mutex_lock(&st->lock);
            if (!st->done) {
                st->done = 1;
                snprintf(st->found, sizeof st->found, "%s", ip);
            }
            pthread_mutex_unlock(&st->lock);
        }
    }
}

int hbs_scan(int port, char *found, size_t foundlen)
{
    struct in_addr me;
    struct scan_state st;
    pthread_t th[48];
    unsigned long addr;
    int mine, i, j, n = 0, started = 0;

    if (port < 1 || port > 65535 || local_ipv4(&me) != 0)
        return -1;
    addr = ntohl(me.s_addr);
    mine = (int)(addr & 0xff);
    memset(&st, 0, sizeof st);
    pthread_mutex_init(&st.lock, NULL);
    st.base[0] = (unsigned char)(addr >> 24);
    st.base[1] = (unsigned char)(addr >> 16);
    st.base[2] = (unsigned char)(addr >> 8);
    st.port = port;
    /* nearest addresses first */
    for (i = 1; i <= 254; i++)
        if (i != mine)
            st.hosts[n++] = (unsigned char)i;
    for (i = 1; i < n; i++) {
        unsigned char v = st.hosts[i];
        int dv = v > mine ? v - mine : mine - v;
        for (j = i - 1; j >= 0; j--) {
            int dj = st.hosts[j] > mine ? st.hosts[j] - mine : mine - st.hosts[j];
            if (dj <= dv)
                break;
            st.hosts[j + 1] = st.hosts[j];
        }
        st.hosts[j + 1] = v;
    }
    st.nhosts = n;
    for (i = 0; i < 48; i++)
        if (pthread_create(&th[started], NULL, scan_worker, &st) == 0)
            started++;
    if (!started)
        scan_worker(&st);
    for (i = 0; i < started; i++)
        pthread_join(th[i], NULL);
    pthread_mutex_destroy(&st.lock);
    if (!st.found[0])
        return -1;
    snprintf(found, foundlen, "%s", st.found);
    return 0;
}
