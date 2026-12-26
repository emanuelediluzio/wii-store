#ifndef WS_HTTP_H
#define WS_HTTP_H
/* Why the last request failed: 1 DNS, 2 socket, 3 connect, 4 headers, 5 body. */
extern int http_error;

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Client HTTP/1.1 minimale sopra i socket di libogc (net_socket, net_connect,
 * net_send, net_recv). Solo http:// (niente TLS): il server è in LAN. */

typedef struct {
    int    status;      /* 200, 206, 404, ... */
    char  *body;        /* allocato con malloc, terminato da '\0'; free() a carico tuo */
    size_t body_len;
} http_response_t;

/* Callback di avanzamento: done/total in byte. Ritorna != 0 per annullare. */
typedef int (*http_progress_cb)(uint64_t done, uint64_t total, void *user);

int  http_init(void);                       /* net_init() con retry; 0 = ok */
int  http_get(const char *url, http_response_t *out);
/* Like http_get, but runs alongside other requests; gives up soon after *go turns false. */
int  http_get_aside(const char *url, http_response_t *out, volatile bool *go);
int  http_post(const char *url, const char *body, http_response_t *out);
int  http_upload(const char *url, const char *file, size_t size);
int  http_delete(const char *url, http_response_t *out);
void http_response_free(http_response_t *r);

/* Scarica url su file, riprendendo da offset (header "Range: bytes=offset-").
 * Il file viene aperto in append se offset > 0. 0 = ok. */
int  http_download(const char *url, const char *dest_path, uint64_t offset,
                   uint64_t total, http_progress_cb cb, void *user);

int http_send_disc(const char *url, char paths[][288], const uint64_t *sizes, int count,
                   uint64_t total, http_progress_cb cb);

#endif
