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
    uint64_t    total_bytes, free_bytes;
} ws_storage_t;

/* Monta SD e USB (FAT32). Ritorna quante periferiche sono montate. */
extern char storage_report[160];
int  storage_init(ws_storage_t devs[DEV_COUNT], bool usb_expected);
void storage_refresh_free(ws_storage_t *dev);
void storage_shutdown(void);

/* Target folder: "<root>wbfs/<Title> [ID]" (Wii) or "<root>games/<Title> [ID]" (GC). */
int storage_game_path(const ws_storage_t *,const char *,const char *,const char *,char *,int);
int  storage_game_dir(const ws_storage_t *dev, const char *title,
                      const char *game_id, const char *platform,
                      char *out, int out_len);

/* Cover folder: "<root>apps/usbloader_gx/images/<ID>.png". */
int  storage_cover_path(const ws_storage_t *dev, const char *game_id,
                        char *out, int out_len);

/* Ocarina cheat codes: "<root>txtcodes/<ID>.txt". */
int  storage_cheats_path(const ws_storage_t *dev, const char *game_id,
                         char *out, int out_len);

typedef struct {
    char     id[7];         /* 6-char ID for games, empty for homebrew */
    char     name[65];      /* display name / folder name */
    char     platform[9];   /* "wii", "gamecube", or "app" */
    char     path[256];     /* full directory path on dev */
    uint64_t size_bytes;
} ws_installed_t;

/* Lists installed Wii/GC games and homebrew apps on dev. Caller frees *out. */
int  storage_list_installed(const ws_storage_t *dev, ws_installed_t **out, int *count);

/* Recursively deletes a directory on SD/USB and refreshes free space. */
int  storage_delete_dir(ws_storage_t *dev, const char *dir_path);
/* Total size of the files under a folder. */
uint64_t storage_dir_size(const char *path);

/* true se il gioco è già installato (esiste <dir>/<ID>.wbfs). */
bool storage_game_installed(const ws_storage_t *dev, const char *game_id);

/* Sostituisce i caratteri non validi su FAT32. */
void storage_sanitize(const char *in, char *out, int out_len);

#endif
