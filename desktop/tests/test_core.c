/* Protocol tests: the core against mock wiiload, 3dslink and nxlink listeners. */
#include "../src/hbs_core.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <zlib.h>

static int failures;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                        \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

typedef struct {
    int lfd, port;
    int status;         /* netloader: the reply to the header */
    unsigned char *buf; /* what the client sent, wiiload: everything */
    size_t len;
    char name[128];
    unsigned char *file; /* netloader: the inflated file */
    size_t filelen;
    unsigned char argv[256];
    size_t argvlen;
    pthread_t th;
} mock_t;

static int rd(int fd, void *p, size_t n)
{
    unsigned char *c = (unsigned char *)p;
    while (n) {
        ssize_t r = recv(fd, c, n, 0);
        if (r <= 0) return -1;
        c += r;
        n -= (size_t)r;
    }
    return 0;
}
static unsigned long le32(const unsigned char *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned long)p[3] << 24);
}

static void listen_on(mock_t *m)
{
    struct sockaddr_in sa;
    socklen_t l = sizeof sa;
    int one = 1;
    m->lfd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(m->lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(m->lfd, (struct sockaddr *)&sa, sizeof sa);
    listen(m->lfd, 4);
    getsockname(m->lfd, (struct sockaddr *)&sa, &l);
    m->port = ntohs(sa.sin_port);
}

static void *wii_server(void *arg)
{
    mock_t *m = (mock_t *)arg;
    int c = accept(m->lfd, NULL, NULL);
    size_t cap = 1 << 20;
    ssize_t r;
    m->buf = (unsigned char *)malloc(cap);
    while ((r = recv(c, m->buf + m->len, cap - m->len, 0)) > 0)
        m->len += (size_t)r;
    close(c);
    return NULL;
}

static void *net_server(void *arg)
{
    mock_t *m = (mock_t *)arg;
    int c = accept(m->lfd, NULL, NULL);
    unsigned char w[4], *packed = NULL;
    size_t nlen, size, plen = 0;
    unsigned long reply;
    if (rd(c, w, 4) || (nlen = le32(w)) >= sizeof m->name || rd(c, m->name, nlen) || rd(c, w, 4)) goto out;
    size = le32(w);
    reply = (unsigned long)(unsigned int)m->status;
    w[0] = reply & 0xff;
    w[1] = (reply >> 8) & 0xff;
    w[2] = (reply >> 16) & 0xff;
    w[3] = (reply >> 24) & 0xff;
    send(c, w, 4, 0);
    if (m->status != 0) goto out;
    m->file = (unsigned char *)malloc(size + 1);
    m->filelen = size;
    packed = (unsigned char *)malloc(size + size / 100 + 1024);
    while (1) {
        uLongf outlen = (uLongf)size;
        size_t n;
        if (plen && uncompress(m->file, &outlen, packed, (uLong)plen) == Z_OK && outlen == size) break;
        if (rd(c, w, 4)) goto out;
        n = le32(w);
        if (rd(c, packed + plen, n)) goto out;
        plen += n;
    }
    memset(w, 0, 4);
    send(c, w, 4, 0);
    if (rd(c, w, 4) == 0) {
        m->argvlen = le32(w);
        rd(c, m->argv, m->argvlen);
    }
out:
    free(packed);
    close(c);
    return NULL;
}

static unsigned char *payload(size_t n)
{
    unsigned char *p = (unsigned char *)malloc(n);
    size_t i;
    for (i = 0; i < n; i++)
        p[i] = (unsigned char)(i % 251);
    return p;
}

static double last_progress;
static void on_progress(double f, void *ctx)
{
    (void)ctx;
    last_progress = f;
}

static void test_wiiload(void)
{
    mock_t m;
    char err[HBS_ERRLEN] = "";
    size_t n = 300000, alen, plen;
    unsigned char *data = payload(n), *got;
    unsigned long unpacked;
    int fd;
    uLongf ol;
    unsigned char *out;

    memset(&m, 0, sizeof m);
    listen_on(&m);
    pthread_create(&m.th, NULL, wii_server, &m);
    fd = hbs_connect("127.0.0.1", m.port, err, sizeof err);
    CHECK(fd >= 0);
    CHECK(hbs_send_wiiload(fd, data, n, "boot.dol", "a  b", on_progress, NULL, err, sizeof err) == 0);
    close(fd);
    pthread_join(m.th, NULL);
    got = m.buf;
    CHECK(m.len > 16 && memcmp(got, "HAXX", 4) == 0);
    CHECK(got[4] == 0 && got[5] == 5);
    alen = (got[6] << 8) | got[7];
    plen = ((unsigned long)got[8] << 24) | (got[9] << 16) | (got[10] << 8) | got[11];
    unpacked = ((unsigned long)got[12] << 24) | (got[13] << 16) | (got[14] << 8) | got[15];
    CHECK(unpacked == n);
    CHECK(m.len == 16 + plen + alen);
    out = (unsigned char *)malloc(n);
    ol = (uLongf)n;
    CHECK(uncompress(out, &ol, got + 16, (uLong)plen) == Z_OK && ol == n && memcmp(out, data, n) == 0);
    CHECK(alen == 13 && memcmp(got + 16 + plen, "boot.dol\0a\0b\0", 13) == 0);
    CHECK(last_progress == 1.0);
    free(out);
    free(m.buf);
    free(data);
    close(m.lfd);
}

static void test_wiiload_long_args(void)
{
    char err[HBS_ERRLEN] = "";
    char *args = (char *)malloc(70001);
    memset(args, 'x', 70000);
    args[70000] = 0;
    CHECK(hbs_send_wiiload(-1, (const unsigned char *)"abc", 3, "a.dol", args, NULL, NULL, err, sizeof err) == -1);
    CHECK(strstr(err, "too long") != NULL);
    free(args);
}

static void run_netloader(int is_3ds, const char *name, const char *args, const char *want_argv, size_t want_len)
{
    mock_t m;
    char err[HBS_ERRLEN] = "";
    size_t n = 300000;
    unsigned char *data = payload(n);
    int fd;
    memset(&m, 0, sizeof m);
    listen_on(&m);
    pthread_create(&m.th, NULL, net_server, &m);
    fd = hbs_connect("127.0.0.1", m.port, err, sizeof err);
    CHECK(fd >= 0);
    CHECK(hbs_send_netloader(fd, data, n, name, args, is_3ds, on_progress, NULL, err, sizeof err) == 0);
    close(fd);
    pthread_join(m.th, NULL);
    CHECK(strcmp(m.name, name) == 0);
    CHECK(m.filelen == n && memcmp(m.file, data, n) == 0);
    CHECK(m.argvlen == want_len && memcmp(m.argv, want_argv, want_len) == 0);
    free(m.file);
    free(data);
    close(m.lfd);
}

static void test_rejected(void)
{
    mock_t m;
    char err[HBS_ERRLEN] = "";
    int fd;
    memset(&m, 0, sizeof m);
    m.status = -2;
    listen_on(&m);
    pthread_create(&m.th, NULL, net_server, &m);
    fd = hbs_connect("127.0.0.1", m.port, err, sizeof err);
    CHECK(fd >= 0);
    CHECK(hbs_send_netloader(fd, (const unsigned char *)"abc", 3, "a.nro", "", 0, NULL, NULL, err, sizeof err) == -1);
    CHECK(strcmp(err, "Rejected: the console has insufficient space.") == 0);
    close(fd);
    pthread_join(m.th, NULL);
    close(m.lfd);
}

static void test_connect_errors(void)
{
    char err[HBS_ERRLEN] = "";
    mock_t m;
    CHECK(hbs_connect("", 4299, err, sizeof err) == -1);
    CHECK(hbs_connect("127.0.0.1", 0, err, sizeof err) == -1);
    memset(&m, 0, sizeof m);
    listen_on(&m);
    close(m.lfd); /* nothing listens on this port now */
    CHECK(hbs_connect("127.0.0.1", m.port, err, sizeof err) == -1);
    CHECK(strstr(err, "refused") != NULL);
}

int main(void)
{
    test_wiiload();
    test_wiiload_long_args();
    run_netloader(0, "game.nro", "-x y", "-x\0y\0", 5);
    run_netloader(1, "game.3dsx", "", "sdmc:/3ds/game.3dsx", 20);
    test_rejected();
    test_connect_errors();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all core tests passed\n");
    return 0;
}
