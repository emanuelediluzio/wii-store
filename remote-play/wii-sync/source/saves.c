#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "saves.h"

wrp_title_t *list_add(wrp_list_t *l, const char *tid)
{
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 16;
        wrp_title_t *n = realloc(l->items, cap * sizeof(*n));
        if (!n) return NULL;
        l->items = n;
        l->cap = cap;
    }
    wrp_title_t *t = &l->items[l->count++];
    memset(t, 0, sizeof(*t));
    snprintf(t->tid, sizeof(t->tid), "%s", tid);
    return t;
}

int title_add(wrp_title_t *t, const char *path, uint32_t size, const char *sha1)
{
    if (t->nfiles == t->cap) {
        int cap = t->cap ? t->cap * 2 : 8;
        wrp_file_t *n = realloc(t->files, cap * sizeof(*n));
        if (!n) return -1;
        t->files = n;
        t->cap = cap;
    }
    wrp_file_t *f = &t->files[t->nfiles++];
    snprintf(f->path, sizeof(f->path), "%s", path);
    f->size = size;
    snprintf(f->sha1, sizeof(f->sha1), "%s", sha1);
    return 0;
}

void list_free(wrp_list_t *l)
{
    for (int i = 0; i < l->count; i++)
        free(l->items[i].files);
    free(l->items);
    memset(l, 0, sizeof(*l));
}

bool valid_tid(const char *tid)
{
    const char *lo;
    if (!strncmp(tid, "gc/", 3)) lo = tid + 3;
    else if (!strncmp(tid, "00010000/", 9) || !strncmp(tid, "00010001/", 9) ||
             !strncmp(tid, "00010004/", 9)) lo = tid + 9;
    else return false;
    return strlen(lo) == 8 && strspn(lo, "0123456789abcdef") == 8;
}

bool valid_path(const char *path)
{
    size_t len = strlen(path), part = 0;
    if (!len || len > 33 || strstr(path, "..")) return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c == '/') {
            if (!part) return false;
            part = 0;
        } else if (isalnum(c) || c == '_' || c == '.' || c == '-') {
            if (++part > 12) return false;
        } else {
            return false;
        }
    }
    return part > 0;
}
