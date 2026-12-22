#ifndef WS_CONFIG_H
#define WS_CONFIG_H
#include <stdbool.h>

#define WS_CONFIG_PATH "sd:/apps/wii-store/config.ini"
#define WS_USB_CONFIG_PATH "usb:/apps/wii-store/config.ini"

typedef struct {
    bool desktop;
    char chat_id[33];
    char server[128];   /* es. "http://192.168.1.10:8090" */
    char device[8];     /* "usb", "sd" oppure "" = chiedi */
} ws_config_t;

/* Legge il file ini. Se manca, riempie i valori predefiniti e torna -1. */
int config_load(ws_config_t *cfg, const char *path);

#endif
