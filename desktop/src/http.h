/* Fetching a link into memory: wininet on Windows, curl (which ships with macOS and nearly every Linux) elsewhere. */
#ifndef HTTP_H
#define HTTP_H

#include <stddef.h>

/* GETs an http or https URL into a malloc'd buffer (free it). 0 on success, else -1 with a message in err. Blocks. */
int hbs_http_get(const char *url, unsigned char **data, size_t *len, size_t max, char *err, size_t errlen);

/* s single-quoted for sh (also used by the updater) */
char *hbs_shell_quote(char *dst, size_t n, const char *s);

#endif
