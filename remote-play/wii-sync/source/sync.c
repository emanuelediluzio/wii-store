#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "http.h"
#include "saves.h"
#include "sha1.h"
#include "sync.h"
#include "ws_json.h"

typedef struct { char *s; size_t len, cap; int bad; } str_t;

static void add(str_t *b, const char *fmt, ...)
{
    va_list ap;
    for (;;) {
        va_start(ap, fmt);
        int n = vsnprintf(b->s ? b->s + b->len : NULL, b->cap - b->len, fmt, ap);
        va_end(ap);
        if (n < 0) break;
        if (b->len + n < b->cap) { b->len += n; return; }
        size_t cap = (b->len + n + 1) * 2;
        char *s = realloc(b->s, cap);
        if (!s) break;
        b->s = s;
        b->cap = cap;
    }
    b->bad = 1;
}

/* {"path":{"sha1":..,"size":..},...}  Paths passed valid_path(): no escaping. */
static void add_files(str_t *b, const wrp_title_t *t)
{
    add(b, "{");
    for (int i = 0; i < t->nfiles; i++)
        add(b, "%s\"%s\":{\"sha1\":\"%s\",\"size\":%u}", i ? "," : "",
            t->files[i].path, t->files[i].sha1, (unsigned)t->files[i].size);
    add(b, "}");
}

static void (*say)(const char *);

static void logf_(const char *fmt, ...)
{
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    say(line);
}

static ws_json_val_t *call_json(const char *server, const char *method, const char *path,
                                const char *body)
{
    char url[320];
    http_response_t r;
    snprintf(url, sizeof(url), "%s%s", server, path);
    if (http_request(method, url, "application/json", body, body ? strlen(body) : 0, &r))
        return NULL;
    ws_json_val_t *v = r.status == 200 ? ws_json_parse(r.body) : NULL;
    http_free(&r);
    return v;
}

static int read_save(const char *tid, const char *path, uint8_t **buf, uint32_t *size)
{
    return strncmp(tid, "gc/", 3) ? nand_read(tid, path, buf, size) : cards_read(tid, buf, size);
}

/* returns 1 committed, 2 conflict (kept on the server), -1 error */
static int upload(const char *server, const wrp_title_t *t, const ws_json_val_t *missing)
{
    for (int i = 0; i < ws_json_arr_len(missing); i++) {
        const ws_json_val_t *m = ws_json_arr_get(missing, i);
        if (!m || m->type != WS_JSON_STR) return -1;
        const wrp_file_t *f = NULL;
        for (int k = 0; k < t->nfiles && !f; k++)
            if (!strcmp(t->files[k].sha1, m->u.str)) f = &t->files[k];
        uint8_t *buf;
        uint32_t size;
        if (!f || read_save(t->tid, f->path, &buf, &size)) return -1;
        char url[320];
        http_response_t r;
        snprintf(url, sizeof(url), "%s/api/v1/blobs/%s", server, f->sha1);
        int rc = http_request("PUT", url, "application/octet-stream", buf, size, &r);
        free(buf);
        int ok = !rc && r.status == 201;
        if (!rc) http_free(&r);
        if (!ok) return -1;
    }
    str_t b = {0};
    add(&b, "{\"title\":\"%s\",\"files\":", t->tid);
    add_files(&b, t);
    add(&b, "}");
    ws_json_val_t *v = b.bad ? NULL : call_json(server, "POST", "/api/v1/devices/wii/commit", b.s);
    free(b.s);
    if (!v) return -1;
    const ws_json_val_t *ok = ws_json_get(v, "ok");
    int rc = ok && ok->type == WS_JSON_BOOL && ok->u.boolean ? 1
           : ws_json_get(v, "conflict") ? 2 : -1;
    ws_json_free(v);
    return rc;
}

/* returns 1 written, 0 skipped, -1 error */
static int download(const char *server, const char *tid, unsigned version)
{
    int card = !strncmp(tid, "gc/", 3);
    if (card ? !cards_available(tid) : !nand_has_title(tid)) return 0;

    char path[128];
    snprintf(path, sizeof(path), "/api/v1/titles/%s/versions/%u", tid, version);
    ws_json_val_t *v = call_json(server, "GET", path, NULL);
    const ws_json_val_t *files = v ? ws_json_get(v, "files") : NULL;
    int rc = -1;
    wrp_list_t list = {0};
    uint8_t **bufs = NULL;
    if (!files || files->type != WS_JSON_OBJECT) goto end;
    int n = files->u.obj.count;
    if (!n) { rc = 0; goto end; }
    wrp_title_t *t = list_add(&list, tid);
    bufs = calloc(n, sizeof(*bufs));
    if (!t || !bufs) goto end;

    for (int i = 0; i < n; i++) {
        const char *name = files->u.obj.keys[i];
        const char *sha = ws_json_str(files->u.obj.vals[i], "sha1", "");
        if (!valid_path(name) || strlen(sha) != 40 || strspn(sha, "0123456789abcdef") != 40) goto end;
        char url[320], got[41];
        http_response_t r;
        snprintf(url, sizeof(url), "%s/api/v1/blobs/%s", server, sha);
        if (http_request("GET", url, NULL, NULL, 0, &r)) goto end;
        sha1_hex(r.body, r.len, got);
        if (r.status != 200 || strcmp(got, sha)) { http_free(&r); goto end; }
        bufs[i] = (uint8_t *)r.body;
        if (title_add(t, name, r.len, sha)) goto end;
    }

    if (card) {
        if (n != 1 || strcmp(t->files[0].path, "card.raw")) goto end;
        if (cards_write(tid, bufs[0], t->files[0].size)) goto end;
    } else if (nand_write_title(t, bufs)) {
        goto end;
    }
    {
        char body[96];
        snprintf(body, sizeof(body), "{\"title\":\"%s\",\"version\":%u}", tid, version);
        ws_json_val_t *a = call_json(server, "POST", "/api/v1/devices/wii/ack", body);
        rc = a ? 1 : -1;
        ws_json_free(a);
    }
end:
    if (bufs && list.count)
        for (int i = 0; i < files->u.obj.count; i++) free(bufs[i]);
    free(bufs);
    list_free(&list);
    ws_json_free(v);
    return rc;
}

int sync_run(const char *server, wrp_sync_result_t *res, void (*log)(const char *msg))
{
    say = log;
    memset(res, 0, sizeof(*res));

    logf_("Reading saves...");
    wrp_list_t list = {0};
    if (nand_scan(&list)) return -1;
    cards_scan(&list);
    logf_("%d save sets on this Wii", list.count);

    str_t b = {0};
    char *games = games_json();
    add(&b, "{\"titles\":{");
    for (int i = 0; i < list.count; i++) {
        add(&b, "%s\"%s\":", i ? "," : "", list.items[i].tid);
        add_files(&b, &list.items[i]);
    }
    add(&b, "},\"games\":%s}", games ? games : "[]");
    free(games);
    ws_json_val_t *plan = b.bad ? NULL : call_json(server, "POST", "/api/v1/devices/wii/plan", b.s);
    free(b.s);
    const ws_json_val_t *actions = plan ? ws_json_get(plan, "actions") : NULL;
    if (!actions || actions->type != WS_JSON_OBJECT) {
        ws_json_free(plan);
        list_free(&list);
        return -1;
    }

    for (int i = 0; i < actions->u.obj.count; i++) {
        const char *tid = actions->u.obj.keys[i];
        const ws_json_val_t *a = actions->u.obj.vals[i];
        const char *kind = ws_json_str(a, "action", "");
        if (!valid_tid(tid) || !strcmp(kind, "none")) continue;
        const wrp_title_t *t = NULL;
        for (int k = 0; k < list.count && !t; k++)
            if (!strcmp(list.items[k].tid, tid)) t = &list.items[k];

        if (!strcmp(kind, "download")) {
            int rc = download(server, tid, (unsigned)ws_json_u64(a, "version", 0));
            if (rc > 0) { res->downloaded++; logf_("%s: progress received", tid); }
            else if (!rc) res->skipped++;
            else { res->errors++; logf_("%s: could not write", tid); }
        } else if (t) {
            int rc = upload(server, t, ws_json_get(a, "missing"));
            if (rc == 1) { res->uploaded++; logf_("%s: sent", tid); }
            else if (rc == 2) { res->conflicts++; logf_("%s: changed in two places", tid); }
            else { res->errors++; logf_("%s: upload failed", tid); }
        }
    }
    ws_json_free(plan);
    list_free(&list);

    ws_json_val_t *done = call_json(server, "POST", "/api/v1/devices/wii/done", "{}");
    if (done) {
        const ws_json_val_t *s = ws_json_get(done, "standby");
        res->standby = s && s->type == WS_JSON_BOOL && s->u.boolean;
        ws_json_free(done);
    }
    return res->errors ? -1 : 0;
}
