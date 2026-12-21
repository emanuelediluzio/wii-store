#ifndef WS_CATALOG_H
#define WS_CATALOG_H

#include <stdint.h>

#define WS_MAX_PARTS 4
#define WS_MAX_CATS  24

typedef enum { ST_NOT_PREPARED, ST_PREPARING, ST_READY, ST_ERROR } ws_state_t;

typedef struct {
    char     name[16];      /* "RMCP01.wbfs", "RMCP01.wbf1", ... */
    uint64_t size;
} ws_part_t;

typedef struct {
    unsigned   directory; /* nonzero for folder rows */
    char       id[7];       /* 6-char ID, e.g. "RMCP01" */
    char       title[65];
    char       platform[9]; /* "wii" / "gamecube" */
    char       region[4];
    char       category[32];
    uint64_t   size;
    ws_state_t state;
    /* Filled by catalog_fetch_detail(): */
    int        part_count;
    ws_part_t  parts[WS_MAX_PARTS];
} ws_game_t;

typedef struct {
    unsigned   parent;
    char       folder_name[65];
    ws_game_t *games;
    int        count;
    char       categories[WS_MAX_CATS][32];
    int        cat_count;
} ws_catalog_t;

int catalog_browse(const char *server, const char *query, const char *category,
                   int folder, ws_catalog_t *out);
/* GET /api/v1/games */
int  catalog_fetch(const char *server, ws_catalog_t *out);
/* GET /api/v1/games?q=...&category=... */
int  catalog_fetch_filtered(const char *server, const char *query,
                            const char *category, ws_catalog_t *out);
/* GET /api/v1/games/<ID> — updates state and parts */
int  catalog_fetch_detail(const char *server, ws_game_t *g);
/* POST /api/v1/games/<ID>/prepare */
int  catalog_prepare(const char *server, ws_game_t *g);
/* GET /api/v1/queue — fetches games queued from PC/remote */
int  catalog_fetch_queue(const char *server, ws_catalog_t *out);
/* DELETE /api/v1/queue/<ID> — removes game from queue after install */
int  catalog_dequeue(const char *server, const char *game_id);
void catalog_free(ws_catalog_t *c);

#endif
