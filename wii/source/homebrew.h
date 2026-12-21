#ifndef WS_HOMEBREW_H
#define WS_HOMEBREW_H

#include <stdint.h>
#include "http.h"

#define WS_HB_MAX_CATS 16

typedef struct {
    char     name[32];
    char     display_name[64];
    char     category[32];
    char     author[32];
    char     short_desc[128];
    uint64_t archive_size;
} ws_homebrew_t;

typedef struct {
    ws_homebrew_t *apps;
    int            count;
    char           categories[WS_HB_MAX_CATS][32];
    int            cat_count;
} ws_hb_catalog_t;

int online_fetch(const char *server, unsigned page, const char *query, ws_hb_catalog_t *out);
int  homebrew_fetch(const char *server, const char *query,
                    const char *category, ws_hb_catalog_t *out);
void homebrew_free(ws_hb_catalog_t *c);
int  homebrew_install(const char *server, const ws_homebrew_t *hb,
                      const char *root, http_progress_cb cb, void *user);

#endif
