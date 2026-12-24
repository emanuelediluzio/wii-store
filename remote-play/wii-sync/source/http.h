#ifndef WRP_HTTP_H
#define WRP_HTTP_H

#include <stddef.h>

/* Plain HTTP/1.x, LAN only (the Wii has no convenient TLS). */

typedef struct {
    int    status;
    char  *body;        /* malloc'd, NUL-terminated, may hold binary data */
    size_t len;
} http_response_t;

/* 0 if a complete response arrived, whatever its status. */
int  http_request(const char *method, const char *url, const char *content_type,
                  const void *body, size_t len, http_response_t *out);
void http_free(http_response_t *r);

#endif
