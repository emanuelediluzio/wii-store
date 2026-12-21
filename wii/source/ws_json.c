#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "ws_json.h"

typedef struct {
    const char *p;
} parser_t;

static void skip_ws(parser_t *ps)
{
    while (*ps->p && (unsigned char)*ps->p <= ' ') ps->p++;
}

static ws_json_val_t *alloc_val(ws_json_type_t t)
{
    ws_json_val_t *v = calloc(1, sizeof(*v));
    if (v) v->type = t;
    return v;
}

static ws_json_val_t *parse_value(parser_t *ps);

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static char *parse_string_raw(parser_t *ps)
{
    if (*ps->p != '"') return NULL;
    ps->p++;

    size_t cap = 32, len = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;

    while (*ps->p && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p++;
        if (c == '\\') {
            char esc = *ps->p++;
            if (!esc) { free(buf); return NULL; }
            switch (esc) {
            case '"':  c = '"';  break;
            case '\\': c = '\\'; break;
            case '/':  c = '/';  break;
            case 'b':  c = '\b'; break;
            case 'f':  c = '\f'; break;
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            case 'u': {
                int code = 0;
                for (int i = 0; i < 4; i++) {
                    int h = hex_val(*ps->p++);
                    if (h < 0) { free(buf); return NULL; }
                    code = (code << 4) | h;
                }
                if (len + 4 >= cap) {
                    cap *= 2;
                    char *nb = realloc(buf, cap);
                    if (!nb) { free(buf); return NULL; }
                    buf = nb;
                }
                if (code < 0x80) {
                    buf[len++] = (char)code;
                } else if (code < 0x800) {
                    buf[len++] = (char)(0xC0 | (code >> 6));
                    buf[len++] = (char)(0x80 | (code & 0x3F));
                } else {
                    buf[len++] = (char)(0xE0 | (code >> 12));
                    buf[len++] = (char)(0x80 | ((code >> 6) & 0x3F));
                    buf[len++] = (char)(0x80 | (code & 0x3F));
                }
                continue;
            }
            default: c = (unsigned char)esc; break;
            }
        }
        if (len + 2 >= cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        buf[len++] = (char)c;
    }
    if (*ps->p != '"') { free(buf); return NULL; }
    ps->p++;
    buf[len] = '\0';
    return buf;
}

static ws_json_val_t *parse_array(parser_t *ps)
{
    ps->p++; /* '[' */
    ws_json_val_t *v = alloc_val(WS_JSON_ARRAY);
    if (!v) return NULL;
    skip_ws(ps);
    if (*ps->p == ']') { ps->p++; return v; }

    int cap = 8;
    v->u.arr.items = malloc((size_t)cap * sizeof(ws_json_val_t *));
    if (!v->u.arr.items) { ws_json_free(v); return NULL; }

    for (;;) {
        skip_ws(ps);
        ws_json_val_t *item = parse_value(ps);
        if (!item) { ws_json_free(v); return NULL; }
        if (v->u.arr.count == cap) {
            cap *= 2;
            ws_json_val_t **ni = realloc(v->u.arr.items, (size_t)cap * sizeof(*ni));
            if (!ni) { ws_json_free(item); ws_json_free(v); return NULL; }
            v->u.arr.items = ni;
        }
        v->u.arr.items[v->u.arr.count++] = item;
        skip_ws(ps);
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == ']') { ps->p++; return v; }
        ws_json_free(v);
        return NULL;
    }
}

static ws_json_val_t *parse_object(parser_t *ps)
{
    ps->p++; /* '{' */
    ws_json_val_t *v = alloc_val(WS_JSON_OBJECT);
    if (!v) return NULL;
    skip_ws(ps);
    if (*ps->p == '}') { ps->p++; return v; }

    int cap = 8;
    v->u.obj.keys = malloc((size_t)cap * sizeof(char *));
    v->u.obj.vals = malloc((size_t)cap * sizeof(ws_json_val_t *));
    if (!v->u.obj.keys || !v->u.obj.vals) { ws_json_free(v); return NULL; }

    for (;;) {
        skip_ws(ps);
        char *key = parse_string_raw(ps);
        if (!key) { ws_json_free(v); return NULL; }
        skip_ws(ps);
        if (*ps->p != ':') { free(key); ws_json_free(v); return NULL; }
        ps->p++;
        skip_ws(ps);
        ws_json_val_t *val = parse_value(ps);
        if (!val) { free(key); ws_json_free(v); return NULL; }

        if (v->u.obj.count == cap) {
            cap *= 2;
            char **nk = realloc(v->u.obj.keys, (size_t)cap * sizeof(char *));
            ws_json_val_t **nv = realloc(v->u.obj.vals, (size_t)cap * sizeof(*nv));
            if (!nk || !nv) {
                free(nk ? nk : v->u.obj.keys);
                free(nv ? nv : v->u.obj.vals);
                v->u.obj.keys = NULL;
                v->u.obj.vals = NULL;
                free(key);
                ws_json_free(val);
                ws_json_free(v);
                return NULL;
            }
            v->u.obj.keys = nk;
            v->u.obj.vals = nv;
        }
        v->u.obj.keys[v->u.obj.count] = key;
        v->u.obj.vals[v->u.obj.count] = val;
        v->u.obj.count++;

        skip_ws(ps);
        if (*ps->p == ',') { ps->p++; continue; }
        if (*ps->p == '}') { ps->p++; return v; }
        ws_json_free(v);
        return NULL;
    }
}

static ws_json_val_t *parse_number(parser_t *ps)
{
    const char *start = ps->p;
    if (*ps->p == '-') ps->p++;
    if (!isdigit((unsigned char)*ps->p)) return NULL;
    while (isdigit((unsigned char)*ps->p)) ps->p++;
    int is_float = 0;
    if (*ps->p == '.') {
        is_float = 1;
        ps->p++;
        while (isdigit((unsigned char)*ps->p)) ps->p++;
    }
    if (*ps->p == 'e' || *ps->p == 'E') {
        is_float = 1;
        ps->p++;
        if (*ps->p == '+' || *ps->p == '-') ps->p++;
        while (isdigit((unsigned char)*ps->p)) ps->p++;
    }
    ws_json_val_t *v = alloc_val(WS_JSON_NUM);
    if (!v) return NULL;
    char *end = NULL;
    v->u.num = strtod(start, &end);
    v->u64_val = (!is_float && *start != '-') ? strtoull(start, NULL, 10)
                                              : (v->u.num > 0 ? (uint64_t)v->u.num : 0);
    return v;
}

static ws_json_val_t *parse_value(parser_t *ps)
{
    skip_ws(ps);
    switch (*ps->p) {
    case '{': return parse_object(ps);
    case '[': return parse_array(ps);
    case '"': {
        char *s = parse_string_raw(ps);
        if (!s) return NULL;
        ws_json_val_t *v = alloc_val(WS_JSON_STR);
        if (!v) { free(s); return NULL; }
        v->u.str = s;
        return v;
    }
    case 't':
        if (strncmp(ps->p, "true", 4) == 0) {
            ps->p += 4;
            ws_json_val_t *v = alloc_val(WS_JSON_BOOL);
            if (v) v->u.boolean = 1;
            return v;
        }
        return NULL;
    case 'f':
        if (strncmp(ps->p, "false", 5) == 0) {
            ps->p += 5;
            ws_json_val_t *v = alloc_val(WS_JSON_BOOL);
            if (v) v->u.boolean = 0;
            return v;
        }
        return NULL;
    case 'n':
        if (strncmp(ps->p, "null", 4) == 0) {
            ps->p += 4;
            return alloc_val(WS_JSON_NULL);
        }
        return NULL;
    default:
        if (*ps->p == '-' || isdigit((unsigned char)*ps->p))
            return parse_number(ps);
        return NULL;
    }
}

ws_json_val_t *ws_json_parse(const char *text)
{
    if (!text) return NULL;
    parser_t ps = { text };
    return parse_value(&ps);
}

void ws_json_free(ws_json_val_t *v)
{
    if (!v) return;
    if (v->type == WS_JSON_STR) {
        free(v->u.str);
    } else if (v->type == WS_JSON_ARRAY) {
        for (int i = 0; i < v->u.arr.count; i++)
            ws_json_free(v->u.arr.items[i]);
        free(v->u.arr.items);
    } else if (v->type == WS_JSON_OBJECT) {
        for (int i = 0; i < v->u.obj.count; i++) {
            free(v->u.obj.keys[i]);
            ws_json_free(v->u.obj.vals[i]);
        }
        free(v->u.obj.keys);
        free(v->u.obj.vals);
    }
    free(v);
}

const ws_json_val_t *ws_json_get(const ws_json_val_t *obj, const char *key)
{
    if (!obj || obj->type != WS_JSON_OBJECT || !key) return NULL;
    for (int i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.keys[i], key) == 0)
            return obj->u.obj.vals[i];
    }
    return NULL;
}

const char *ws_json_str(const ws_json_val_t *obj, const char *key, const char *def)
{
    const ws_json_val_t *v = ws_json_get(obj, key);
    return (v && v->type == WS_JSON_STR && v->u.str) ? v->u.str : def;
}

uint64_t ws_json_u64(const ws_json_val_t *obj, const char *key, uint64_t def)
{
    const ws_json_val_t *v = ws_json_get(obj, key);
    return (v && v->type == WS_JSON_NUM) ? v->u64_val : def;
}

int ws_json_arr_len(const ws_json_val_t *arr)
{
    return (arr && arr->type == WS_JSON_ARRAY) ? arr->u.arr.count : 0;
}

const ws_json_val_t *ws_json_arr_get(const ws_json_val_t *arr, int idx)
{
    if (!arr || arr->type != WS_JSON_ARRAY || idx < 0 || idx >= arr->u.arr.count)
        return NULL;
    return arr->u.arr.items[idx];
}
