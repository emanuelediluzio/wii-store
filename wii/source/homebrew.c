#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "homebrew.h"
#include "ws_json.h"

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

static void mkdir_parents(const char *file_path)
{
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", file_path);
    for (char *p = tmp; *p; p++) {
        if (*p == '/' && p > tmp && *(p - 1) != ':') {
            *p = '\0';
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
}

static int fetch_page(const char *server, unsigned page, const ws_filters_t *filters, const char *query,
                   const char *category, ws_hb_catalog_t *out)
{
    char q_enc[384] = "", c_enc[96] = "", url[768];
    if (query && query[0]) url_encode(query, q_enc, sizeof(q_enc));
    if (category && category[0]) url_encode(category, c_enc, sizeof(c_enc));

    if (page) {
        char initial[2] = {" 0ABCDEFGHIJKLMNOPQRSTUVWXYZ"[filters->initial], 0};
        if (!filters->initial) initial[0] = 0;
        snprintf(url, sizeof url, "%s/api/v1/online?page=%u&q=%s&initial=%s&genre=%s&year=%d&sort=%d&view=grid&platform=%s",
                 server, page, q_enc, initial, filters->genre ? ws_genres[filters->genre] : "",
                 filters->year, filters->sort, filters->gc ? "gamecube" : "wii");
        if (filters->home) strncat(url, "&home=1", sizeof url - strlen(url) - 1);
    } else {
        snprintf(url, sizeof(url), "%s/api/v1/homebrew?q=%s&category=%s", server, q_enc, c_enc);
    }
    memset(out, 0, sizeof(*out));

    http_response_t r;
    int rc = http_get(url, &r);
    if (!rc && r.status == 403) {
        http_response_free(&r);
        return -2;
    }
    if (rc != 0 || r.status != 200) {
        http_response_free(&r);
        return -1;
    }

    ws_json_val_t *root = ws_json_parse(r.body);
    http_response_free(&r);
    if (!root) return -1;

    if (page) {
        if (ws_json_get(root, "error")) { ws_json_free(root); return -1; }
        out->loading = ws_json_u64(root, "loading", 0);
        out->partial = ws_json_u64(root, "partial", 0);
        out->total = ws_json_u64(root, "total", 0);
        out->pages = ws_json_u64(root, "pages", 0);
        if (!out->loading && !out->pages) { ws_json_free(root); return -3; }
        out->home = ws_json_u64(root, "home", 0);
        const ws_json_val_t *counts = ws_json_get(root, "counts");
        for (int i = 0; i < 2 && i < ws_json_arr_len(counts); i++) {
            const ws_json_val_t *c = ws_json_arr_get(counts, i);
            out->row_count[i] = c && c->type == WS_JSON_NUM ? (int)c->u64_val : 0;
        }
    }
    const ws_json_val_t *cats = ws_json_get(root, "categories");
    int ncats = ws_json_arr_len(cats);
    for (int i = 0; i < ncats && out->cat_count < WS_HB_MAX_CATS; i++) {
        const ws_json_val_t *cv = ws_json_arr_get(cats, i);
        if (cv && cv->type == WS_JSON_STR && cv->u.str) {
            snprintf(out->categories[out->cat_count++], 32, "%s", cv->u.str);
        }
    }

    const ws_json_val_t *arr = ws_json_get(root, "apps");
    int n = ws_json_arr_len(arr);
    if (n > 0) {
        out->apps = calloc((size_t)n, sizeof(ws_homebrew_t));
        if (!out->apps) {
            ws_json_free(root);
            return -1;
        }
        for (int i = 0; i < n; i++) {
            const ws_json_val_t *item = ws_json_arr_get(arr, i);
            ws_homebrew_t *a = &out->apps[i];
            snprintf(a->name, sizeof(a->name), "%s", ws_json_str(item, "name", ""));
            snprintf(a->display_name, sizeof(a->display_name), "%s", ws_json_str(item, "display_name", a->name));
            snprintf(a->category, sizeof(a->category), "%s", ws_json_str(item, "category", "utilities"));
            snprintf(a->year, sizeof a->year, "%s", ws_json_str(item, "year", ""));
            snprintf(a->author, sizeof(a->author), "%s", ws_json_str(item, "author", ""));
            snprintf(a->short_desc, sizeof(a->short_desc), "%s", ws_json_str(item, "short_desc", ""));
            snprintf(a->icon,sizeof a->icon,"%s",ws_json_str(item,"icon",""));
            snprintf(a->version,sizeof a->version,"%s",ws_json_str(item,"version",""));
            snprintf(a->platform, sizeof a->platform, "%s", ws_json_str(item, "platform", "wii"));
            a->installed_size=ws_json_u64(item,"installed_size",0);
            a->archive_size = ws_json_u64(item, "archive_size", 0);
        }
        out->count = n;
    }

    ws_json_free(root);
    return 0;
}

void homebrew_free(ws_hb_catalog_t *c)
{
    free(c->apps);
    c->apps = NULL;
    c->count = 0;
    c->cat_count = 0;
}

int homebrew_install(const char *server, const ws_homebrew_t *hb,
                     const char *root, http_progress_cb cb, void *user)
{
    char url[768];
    snprintf(url, sizeof(url), "%s/api/v1/homebrew/%s/files", server, hb->name);

    http_response_t r;
    if (http_get(url, &r) != 0 || r.status != 200) {
        http_response_free(&r);
        return -1;
    }

    ws_json_val_t *json = ws_json_parse(r.body);
    http_response_free(&r);
    if (!json) return -1;

    const ws_json_val_t *files = ws_json_get(json, "files");
    int n = ws_json_arr_len(files);
    if (n <= 0) {
        ws_json_free(json);
        return -1;
    }

    int rc = 0;
    for (int i = 0; i < n; i++) {
        const ws_json_val_t *f = ws_json_arr_get(files, i);
        const char *rel = ws_json_str(f, "path", "");
        uint64_t sz = ws_json_u64(f, "size", 0);
        if (!rel[0] || strlen(rel)>320 || strstr(rel, "..") || strpbrk(rel,":\\") || *rel=='/') {rc=-1;break;}

        /* OSC zips typically contain apps/<slug>/...; if not, place under apps/<name>/ */
        char dest[512];
        if (strncmp(rel, "apps/", 5) == 0)
            snprintf(dest, sizeof(dest), "%s%s", root, rel);
        else
            snprintf(dest, sizeof(dest), "%sapps/%s/%s", root, hb->name, rel);

        mkdir_parents(dest);
        snprintf(url, sizeof(url), "%s/api/v1/homebrew/%s/file/%s",
                 server, hb->name, rel);
        const char *key=ws_json_str(f,"key",NULL);
        if(key) snprintf(url,sizeof url,"%s/api/v1/homebrew/%s/file/%s",server,hb->name,key);
        char tmp[528],old[528];
        snprintf(tmp,sizeof tmp,"%s.ws-part",dest);
        snprintf(old,sizeof old,"%s.ws-old",dest);
        int dl = http_download(url, tmp, 0, sz, cb, user);
        if(!dl){
            struct stat st;
            bool exists=stat(dest,&st)==0;
            if(stat(tmp,&st)!=0||(uint64_t)st.st_size!=sz)dl=-1;
            else if(exists&&rename(dest,old)!=0)dl=-1;
            else if(rename(tmp,dest)!=0){if(exists)rename(old,dest);dl=-1;}
            else if(exists)remove(old);
        }
        if(dl)remove(tmp);
        if (dl != 0) { rc = dl; break; }
    }

    ws_json_free(json);
    return rc;
}

int homebrew_fetch(const char *server, const char *query,
                   const char *category, ws_hb_catalog_t *out)
{
    return fetch_page(server, 0, NULL, query, category, out);
}

int online_fetch(const char *server, unsigned page, const ws_filters_t *filters, ws_hb_catalog_t *out)
{
    return fetch_page(server, page, filters, filters->query, NULL, out);
}
