/* HTTP over libogc sockets; adapted from wii-store's client. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <network.h>
#include "http.h"

#define MAX_BODY (17u << 20)        /* a 16 MiB memory card plus margin */
#define CHUNK    (8 * 1024)

static int send_all(int s, const char *p, size_t len)
{
    while (len) {
        s32 n = net_send(s, p, len > CHUNK ? CHUNK : (s32)len, 0);
        if (n <= 0) return -1;
        p += n;
        len -= n;
    }
    return 0;
}

static int open_url(const char *url, char *host, size_t host_sz, int *port, const char **path)
{
    if (strncmp(url, "http://", 7)) return -1;
    const char *p = url + 7, *slash = strchr(p, '/');
    const char *end = slash ? slash : p + strlen(p);
    const char *colon = memchr(p, ':', end - p);
    size_t n = (colon ? colon : end) - p;
    if (!n || n >= host_sz) return -1;
    memcpy(host, p, n);
    host[n] = '\0';
    *port = colon ? atoi(colon + 1) : 80;
    *path = slash ? slash : "/";

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(*port);
    if (!inet_aton(host, &sa.sin_addr)) {
        struct hostent *he = net_gethostbyname(host);
        if (!he || !he->h_addr_list || !he->h_addr_list[0]) return -1;
        memcpy(&sa.sin_addr, he->h_addr_list[0], sizeof(sa.sin_addr));
    }
    int s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (s < 0) return -1;
    if (net_connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        net_close(s);
        return -1;
    }
    return s;
}

int http_request(const char *method, const char *url, const char *content_type,
                 const void *body, size_t len, http_response_t *out)
{
    char host[128], head[768];
    const char *path;
    int port;
    memset(out, 0, sizeof(*out));
    int s = open_url(url, host, sizeof(host), &port, &path);
    if (s < 0) return -1;

    int n = snprintf(head, sizeof(head),
                     "%s %s HTTP/1.0\r\nHost: %s:%d\r\nContent-Type: %s\r\n"
                     "Content-Length: %u\r\nConnection: close\r\n\r\n",
                     method, path, host, port,
                     content_type ? content_type : "application/json", (unsigned)len);
    if (n <= 0 || n >= (int)sizeof(head) || send_all(s, head, n) || (len && send_all(s, body, len)))
        goto fail;

    /* read everything: the server closes the connection when done */
    size_t cap = 4 * CHUNK, total = 0;
    char *buf = malloc(cap);
    if (!buf) goto fail;
    for (;;) {
        if (total + CHUNK + 1 > cap) {
            char *nb = cap < 2 * MAX_BODY ? realloc(buf, cap *= 2) : NULL;
            if (!nb) { free(buf); goto fail; }
            buf = nb;
        }
        s32 r = net_recv(s, buf + total, CHUNK, 0);
        if (r < 0) { free(buf); goto fail; }
        if (!r) break;
        total += r;
    }
    net_close(s);
    buf[total] = '\0';

    char *sep = strstr(buf, "\r\n\r\n");
    char *sp = strchr(buf, ' ');
    if (!sep || !sp) { free(buf); return -1; }
    out->status = atoi(sp + 1);
    long expected = -1;
    for (char *l = buf; l && l < sep; l = strstr(l, "\r\n"), l = l ? l + 2 : NULL)
        if (!strncasecmp(l, "Content-Length:", 15)) expected = strtol(l + 15, NULL, 10);
    size_t start = sep + 4 - buf;
    out->len = total - start;
    if (expected >= 0 && out->len != (size_t)expected) { free(buf); return -1; }
    memmove(buf, buf + start, out->len + 1);
    out->body = buf;
    return 0;

fail:
    net_close(s);
    return -1;
}

void http_free(http_response_t *r)
{
    free(r->body);
    memset(r, 0, sizeof(*r));
}
