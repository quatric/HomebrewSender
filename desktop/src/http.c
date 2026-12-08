#include "http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void say(char *err, size_t errlen, const char *msg)
{
    if (err && errlen)
        snprintf(err, errlen, "%s", msg);
}

static int is_http(const char *url)
{
    return strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0;
}

#ifdef _WIN32

#include <windows.h>
#include <wininet.h>

char *hbs_shell_quote(char *dst, size_t n, const char *s)
{
    snprintf(dst, n, "\"%s\"", s);
    return dst;
}

int hbs_http_get(const char *url, unsigned char **data, size_t *len, size_t max, char *err, size_t errlen)
{
    HINTERNET s, h;
    DWORD code = 0, cl = sizeof code, got;
    unsigned char *buf = NULL, chunk[1 << 14];
    size_t n = 0, cap = 0;
    if (!is_http(url)) {
        say(err, errlen, "Only http and https links.");
        return -1;
    }
    s = InternetOpenA("homebrew-sender", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!s) {
        say(err, errlen, "Could not reach the network.");
        return -1;
    }
    h = InternetOpenUrlA(s, url, NULL, 0,
                         INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI, 0);
    if (!h) {
        InternetCloseHandle(s);
        say(err, errlen, "Could not reach that address.");
        return -1;
    }
    HttpQueryInfoA(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &cl, NULL);
    if (code != 200) {
        char m[80];
        snprintf(m, sizeof m, "The server answered HTTP %lu.", (unsigned long)code);
        say(err, errlen, m);
        goto fail;
    }
    while (InternetReadFile(h, chunk, sizeof chunk, &got) && got) {
        if (n + got > max) {
            say(err, errlen, "That file is too large.");
            goto fail;
        }
        if (n + got > cap) {
            unsigned char *nb;
            cap = cap ? cap * 2 : (1 << 16);
            while (cap < n + got)
                cap *= 2;
            nb = (unsigned char *)realloc(buf, cap);
            if (!nb) {
                say(err, errlen, "Out of memory.");
                goto fail;
            }
            buf = nb;
        }
        memcpy(buf + n, chunk, got);
        n += got;
    }
    InternetCloseHandle(h);
    InternetCloseHandle(s);
    if (!buf) {
        buf = (unsigned char *)malloc(1);
        if (!buf)
            return -1;
    }
    *data = buf;
    *len = n;
    return 0;
fail:
    free(buf);
    InternetCloseHandle(h);
    InternetCloseHandle(s);
    return -1;
}

#else

#include <ctype.h>

char *hbs_shell_quote(char *dst, size_t n, const char *s)
{
    size_t o = 0;
    if (n < 3) {
        if (n)
            dst[0] = 0;
        return dst;
    }
    dst[o++] = '\'';
    for (; *s && o + 5 < n; s++) {
        if (*s == '\'') {
            memcpy(dst + o, "'\\''", 4);
            o += 4;
        } else
            dst[o++] = *s;
    }
    dst[o++] = '\'';
    dst[o] = 0;
    return dst;
}

int hbs_http_get(const char *url, unsigned char **data, size_t *len, size_t max, char *err, size_t errlen)
{
    char q[2048], cmd[2300];
    unsigned char *buf = NULL;
    size_t n = 0, cap = 0, k;
    FILE *p;
    int rc;
    if (!is_http(url)) {
        say(err, errlen, "Only http and https links.");
        return -1;
    }
    hbs_shell_quote(q, sizeof q, url);
    snprintf(cmd, sizeof cmd, "curl -fsSL -m 120 %s 2>/dev/null", q);
    p = popen(cmd, "r");
    if (!p) {
        say(err, errlen, "Could not start curl.");
        return -1;
    }
    for (;;) {
        if (n + 65536 > cap) {
            unsigned char *nb;
            cap = cap ? cap * 2 : (1 << 17);
            nb = (unsigned char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                pclose(p);
                say(err, errlen, "Out of memory.");
                return -1;
            }
            buf = nb;
        }
        k = fread(buf + n, 1, cap - n, p);
        if (!k)
            break;
        n += k;
        if (n > max) {
            free(buf);
            pclose(p);
            say(err, errlen, "That file is too large.");
            return -1;
        }
    }
    rc = pclose(p);
    if (rc != 0 || n == 0) {
        free(buf);
        say(err, errlen, "The download failed (is the link right, and is curl installed?).");
        return -1;
    }
    *data = buf;
    *len = n;
    return 0;
}

#endif
