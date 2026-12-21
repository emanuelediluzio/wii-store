#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "catalog.h"
#include "http.h"
#include "ws_json.h"

static ws_state_t parse_state(const char *s)
{
    if (!s) return ST_NOT_PREPARED;
    if (strcmp(s, "ready") == 0) return ST_READY;
    if (strcmp(s, "preparing") == 0) return ST_PREPARING;
    if (strcmp(s, "error") == 0) return ST_ERROR;
    return ST_NOT_PREPARED;
}

static void url_encode(const char *in, char *out, size_t out_sz)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; in && in[i] && j + 4 < out_sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out[j++] = (char)c;
        } else {
            out[j++] = '%';
            out[j++] = hex[c >> 4];
            out[j++] = hex[c & 0xF];
        }
    }
    out[j] = '\0';
}

int catalog_fetch_filtered(const char *server, const char *query,
                            const char *category, ws_catalog_t *out)
{
    return catalog_browse(server, query, category, -1, out);
}

int catalog_browse(const char *server, const char *query, const char *category,
                   int folder, ws_catalog_t *out)
{
    char q_enc[384] = "", c_enc[96] = "", url[768];
    if (query && query[0]) url_encode(query, q_enc, sizeof(q_enc));
    if (category && category[0]) url_encode(category, c_enc, sizeof(c_enc));

    snprintf(url, sizeof(url), "%s/api/v1/games?q=%s&category=%s",
             server, q_enc, c_enc);
    if (folder >= 0) {
        size_t used = strlen(url);
        snprintf(url + used, sizeof(url) - used, "&folder=%d", folder);
    }
    memset(out, 0, sizeof(*out));

    http_response_t r;
    if (http_get(url, &r) != 0 || r.status != 200) {
        http_response_free(&r);
        return -1;
    }

    ws_json_val_t *root = ws_json_parse(r.body);
    http_response_free(&r);
    if (!root) return -1;

    out->parent = ws_json_u64(root, "parent", 0);
    snprintf(out->folder_name, sizeof(out->folder_name), "%s", ws_json_str(root, "folderName", "Games"));
    const ws_json_val_t *cats = ws_json_get(root, "categories");
    int ncats = ws_json_arr_len(cats);
    for (int i = 0; i < ncats && out->cat_count < WS_MAX_CATS; i++) {
        const ws_json_val_t *cv = ws_json_arr_get(cats, i);
        if (cv && cv->type == WS_JSON_STR && cv->u.str) {
            snprintf(out->categories[out->cat_count++], 32, "%s", cv->u.str);
        }
    }

    const ws_json_val_t *arr = ws_json_get(root, "games");
    int n = ws_json_arr_len(arr);
    if (n > 0) {
        out->games = calloc((size_t)n, sizeof(ws_game_t));
        if (!out->games) {
            ws_json_free(root);
            return -1;
        }
        for (int i = 0; i < n; i++) {
            const ws_json_val_t *item = ws_json_arr_get(arr, i);
            ws_game_t *g = &out->games[i];
            g->directory = ws_json_u64(item, "directory", 0);
            snprintf(g->id, sizeof(g->id), "%s", ws_json_str(item, "id", ""));
            snprintf(g->title, sizeof(g->title), "%s", ws_json_str(item, "title", g->id));
            snprintf(g->platform, sizeof(g->platform), "%s", ws_json_str(item, "platform", "wii"));
            snprintf(g->region, sizeof(g->region), "%s", ws_json_str(item, "region", "?"));
            snprintf(g->category, sizeof(g->category), "%s", ws_json_str(item, "category", "WII"));
            g->size = ws_json_u64(item, "size", 0);
            g->state = parse_state(ws_json_str(item, "state", "not_prepared"));
        }
        out->count = n;
    }

    ws_json_free(root);
    return 0;
}

int catalog_fetch(const char *server, ws_catalog_t *out)
{
    return catalog_fetch_filtered(server, NULL, NULL, out);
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

    ws_json_val_t *root = ws_json_parse(r.body);
    http_response_free(&r);
    if (!root) return -1;

    g->state = parse_state(ws_json_str(root, "state", "not_prepared"));
    const ws_json_val_t *parts = ws_json_get(root, "parts");
    int n = ws_json_arr_len(parts);
    if (n > WS_MAX_PARTS) { ws_json_free(root); return -1; }
    g->part_count = 0;
    for (int i = 0; i < n && g->part_count < WS_MAX_PARTS; i++) {
        const ws_json_val_t *p = ws_json_arr_get(parts, i);
        ws_part_t *dst = &g->parts[g->part_count++];
        snprintf(dst->name, sizeof(dst->name), "%s", ws_json_str(p, "name", ""));
        dst->size = ws_json_u64(p, "size", 0);
    }

    ws_json_free(root);
    return 0;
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

int catalog_fetch_queue(const char *server, ws_catalog_t *out)
{
    char url[256];
    snprintf(url, sizeof(url), "%s/api/v1/queue", server);
    memset(out, 0, sizeof(*out));

    http_response_t r;
    if (http_get(url, &r) != 0 || r.status != 200) {
        http_response_free(&r);
        return -1;
    }

    ws_json_val_t *root = ws_json_parse(r.body);
    http_response_free(&r);
    if (!root) return -1;

    const ws_json_val_t *arr = ws_json_get(root, "queue");
    int n = ws_json_arr_len(arr);
    if (n > 0) {
        out->games = calloc((size_t)n, sizeof(ws_game_t));
        if (!out->games) { ws_json_free(root); return -1; }
        for (int i = 0; i < n; i++) {
            const ws_json_val_t *item = ws_json_arr_get(arr, i);
            ws_game_t *g = &out->games[i];
            snprintf(g->id, sizeof(g->id), "%s", ws_json_str(item, "id", ""));
            snprintf(g->title, sizeof(g->title), "%s", ws_json_str(item, "title", g->id));
            snprintf(g->platform, sizeof(g->platform), "%s", ws_json_str(item, "platform", "wii"));
            snprintf(g->region, sizeof(g->region), "%s", ws_json_str(item, "region", "?"));
            snprintf(g->category, sizeof(g->category), "%s", ws_json_str(item, "category", "WII"));
            g->size = ws_json_u64(item, "size", 0);
            g->state = parse_state(ws_json_str(item, "state", "not_prepared"));
        }
        out->count = n;
    }
    ws_json_free(root);
    return 0;
}

int catalog_dequeue(const char *server, const char *game_id)
{
    char url[256];
    snprintf(url, sizeof(url), "%s/api/v1/queue/%s", server, game_id);
    http_response_t r;
    int rc = http_delete(url, &r);
    int ok = (rc == 0 && r.status == 200);
    http_response_free(&r);
    return ok ? 0 : -1;
}

void catalog_free(ws_catalog_t *c)
{
    free(c->games);
    c->games = NULL;
    c->count = 0;
    c->cat_count = 0;
}
