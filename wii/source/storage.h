#ifndef WS_STORAGE_H
#define WS_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { DEV_SD = 0, DEV_USB, DEV_COUNT } ws_device_t;

typedef struct {
    ws_device_t id;
    const char *name;       /* "sd" / "usb" */
    const char *root;       /* "sd:/" / "usb:/" */
    bool        mounted;
    uint64_t    free_bytes;
} ws_storage_t;

/* Monta SD e USB (FAT32). Ritorna quante periferiche sono montate. */
int  storage_init(ws_storage_t devs[DEV_COUNT]);
void storage_refresh_free(ws_storage_t *dev);
void storage_shutdown(void);

/* Cartella USB Loader GX: "<root>wbfs/<Titolo> [ID]". Crea le cartelle. */
int  storage_game_dir(const ws_storage_t *dev, const char *title,
                      const char *game_id, char *out, int out_len);

/* true se il gioco è già installato (esiste <dir>/<ID>.wbfs). */
bool storage_game_installed(const ws_storage_t *dev, const char *game_id);

/* Sostituisce i caratteri non validi su FAT32. */
void storage_sanitize(const char *in, char *out, int out_len);

#endif
