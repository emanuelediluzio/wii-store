#ifndef WS_HOMEBREW_H
#define WS_HOMEBREW_H

#include <stdint.h>
#include "http.h"

#define WS_HB_MAX_CATS 16

typedef struct {
    char     name[80];
    char     display_name[64];
    char     category[32];
    char     year[8];
    char     author[32];
    char     short_desc[128];
    uint64_t archive_size, installed_size;
    char icon[32], version[32];
    char platform[12]; /* "wii" or "gamecube" for Roms Games Shop rows */
    unsigned released;  /* Open Shop Channel release date (Unix time), 0 if unknown */
} ws_homebrew_t;

typedef struct {
    ws_homebrew_t *apps;
    int            count;
    char           categories[WS_HB_MAX_CATS][32];
    int            cat_count;
    int total, pages, loading, partial;
    int home, row_count[2]; /* shop home: two labelled rows (labels in categories) */
} ws_hb_catalog_t;

typedef struct {
    char query[128];
    int initial, genre, year, sort;
    int gc; /* 1 = GameCube catalog */
    int home; /* 1 = shop home (For you, Friends are playing, Best sellers) */
} ws_filters_t;
extern const char *ws_genres[];
extern const char *ws_sorts[];
int online_fetch(const char *server, unsigned page, const ws_filters_t *filters, ws_hb_catalog_t *out);
int  homebrew_fetch(const char *server, const char *query,
                    const char *category, ws_hb_catalog_t *out);
void homebrew_free(ws_hb_catalog_t *c);
/* Extracts a ZIP under root (apps/... kept, other paths go to apps/<slug>/); CRC checked. */
int homebrew_unzip(const char *zip, const char *root, const char *slug);
int  homebrew_install(const char *server, const ws_homebrew_t *hb,
                      const char *root, http_progress_cb cb, void *user);

#endif
