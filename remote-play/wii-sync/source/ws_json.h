#ifndef WS_JSON_H
#define WS_JSON_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    WS_JSON_NULL,
    WS_JSON_BOOL,
    WS_JSON_NUM,
    WS_JSON_STR,
    WS_JSON_ARRAY,
    WS_JSON_OBJECT
} ws_json_type_t;

typedef struct ws_json_val ws_json_val_t;

struct ws_json_val {
    ws_json_type_t type;
    union {
        int      boolean;
        double   num;
        uint64_t u64;
        char    *str;
        struct {
            ws_json_val_t **items;
            int             count;
        } arr;
        struct {
            char          **keys;
            ws_json_val_t **vals;
            int             count;
        } obj;
    } u;
    uint64_t u64_val;
};

ws_json_val_t       *ws_json_parse(const char *text);
void                 ws_json_free(ws_json_val_t *v);
const ws_json_val_t *ws_json_get(const ws_json_val_t *obj, const char *key);
const char          *ws_json_str(const ws_json_val_t *obj, const char *key, const char *def);
uint64_t             ws_json_u64(const ws_json_val_t *obj, const char *key, uint64_t def);
int                  ws_json_arr_len(const ws_json_val_t *arr);
const ws_json_val_t *ws_json_arr_get(const ws_json_val_t *arr, int idx);

#endif
