#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "catalog.h"
#include "http.h"

/*
 * TODO: parsing JSON. Consiglio: copiare cJSON (cJSON.c + cJSON.h, licenza
 * MIT, un solo file) in source/ e usare cJSON_Parse sul body di http_get.
 * Formato della risposta: vedi store/README.md, sezione "API".
 */

int catalog_fetch(const char *server, ws_catalog_t *out)
{
    char url[256];
    snprintf(url, sizeof(url), "%s/api/v1/games", server);
    memset(out, 0, sizeof(*out));

    http_response_t r;
    if (http_get(url, &r) != 0 || r.status != 200) {
        http_response_free(&r);
        return -1;
    }
    /* TODO: cJSON_Parse(r.body) -> "games": [ {id,title,platform,region,size,state} ] */
    http_response_free(&r);
    return -1;
}

int catalog_fetch_detail(const char *server, ws_game_t *g)
{
    char url[256];
    snprintf(url, sizeof(url), "%s/api/v1/games/%s", server, g->id);
    http_response_t r;
    if (http_get(url, &r) != 0 || r.status != 200) {
        http_response_free(&r);
        return -1;
    }
    /* TODO: aggiornare g->state e g->parts dal JSON ("parts": [{name,size}]) */
    http_response_free(&r);
    return -1;
}

int catalog_prepare(const char *server, ws_game_t *g)
{
    char url[256];
    snprintf(url, sizeof(url), "%s/api/v1/games/%s/prepare", server, g->id);
    http_response_t r;
    int rc = http_post(url, "", &r);
    int ok = (rc == 0 && r.status == 202);
    http_response_free(&r);
    if (ok) g->state = ST_PREPARING;
    return ok ? 0 : -1;
}

void catalog_free(ws_catalog_t *c)
{
    free(c->games);
    c->games = NULL;
    c->count = 0;
}
