#include <stdlib.h>
#include <string.h>
#include <network.h>
#include "http.h"

/*
 * TODO (implementazione):
 *  1. parse_url(): "http://host:port/path" -> host, port (default 80), path.
 *     L'host è un IP in LAN: inet_aton() basta, niente DNS (net_gethostbyname
 *     esiste ma serve solo se usi nomi).
 *  2. connect: net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP) + net_connect().
 *  3. invia "GET <path> HTTP/1.1\r\nHost: ...\r\nConnection: close\r\n"
 *     (+ "Range: bytes=N-\r\n" per i download ripresi) + "\r\n".
 *  4. leggi gli header fino a "\r\n\r\n", estrai status e Content-Length.
 *  5. corpo: per le API leggi tutto in memoria (JSON piccolo);
 *     per http_download scrivi a blocchi (64 KiB) con fwrite e chiama cb.
 *  6. net_recv può restituire meno byte: cicla; <0 = errore, 0 = fine.
 *  Note: net_* lavorano in modo bloccante; per non congelare la UI tieni i
 *  blocchi piccoli e aggiorna lo schermo dentro cb (o usa un LWP thread).
 */

int http_init(void)
{
    for (int i = 0; i < 5; i++)
        if (net_init() >= 0) return 0;   /* net_init può fallire al primo colpo */
    return -1;
}

int http_get(const char *url, http_response_t *out)
{
    (void)url;
    memset(out, 0, sizeof(*out));
    return -1; /* TODO */
}

int http_post(const char *url, const char *body, http_response_t *out)
{
    (void)url; (void)body;
    memset(out, 0, sizeof(*out));
    return -1; /* TODO: come http_get, con Content-Length e corpo */
}

void http_response_free(http_response_t *r)
{
    free(r->body);
    r->body = NULL;
    r->body_len = 0;
}

int http_download(const char *url, const char *dest_path, uint64_t offset,
                  uint64_t total, http_progress_cb cb, void *user)
{
    (void)url; (void)dest_path; (void)offset; (void)total; (void)cb; (void)user;
    return -1; /* TODO */
}
