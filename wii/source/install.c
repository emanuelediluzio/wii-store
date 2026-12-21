#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "install.h"

#define SPACE_MARGIN (64ULL << 20)   /* 64 MiB di margine */

static uint64_t file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (uint64_t)st.st_size : 0;
}

ws_install_result_t install_game(const char *server, ws_game_t *g,
                                 ws_storage_t *dev,
                                 http_progress_cb cb, void *user)
{
    /* 1. preparazione sul server */
    if (catalog_fetch_detail(server, g) != 0) return INST_SERVER_ERROR;
    if (g->state == ST_NOT_PREPARED && catalog_prepare(server, g) != 0)
        return INST_SERVER_ERROR;
    while (g->state == ST_PREPARING) {
        /* TODO: mostrare "il server sta preparando il gioco..." e permettere
         *       di annullare con B (la conversione con wit richiede minuti). */
        sleep(2);
        if (catalog_fetch_detail(server, g) != 0) return INST_SERVER_ERROR;
    }
    if (g->state != ST_READY || g->part_count == 0) return INST_PREPARE_FAILED;

    /* 2. spazio */
    uint64_t need = 0;
    for (int i = 0; i < g->part_count; i++) need += g->parts[i].size;
    storage_refresh_free(dev);
    if (dev->free_bytes < need + SPACE_MARGIN) return INST_NO_SPACE;

    /* 3. cartella */
    char dir[256];
    if (storage_game_dir(dev, g->title, g->id, dir, sizeof(dir)) != 0)
        return INST_DOWNLOAD_FAILED;

    /* 4. download: prima le parti .wbf1.., per ultima la .wbfs */
    for (int k = 0; k < g->part_count; k++) {
        int i = (k + 1) % g->part_count;   /* 1,2,..,0 */
        const ws_part_t *p = &g->parts[i];

        char final_path[320], tmp_path[328], url[256];
        snprintf(final_path, sizeof(final_path), "%s/%s", dir, p->name);
        snprintf(tmp_path, sizeof(tmp_path), "%s.part", final_path);
        snprintf(url, sizeof(url), "%s/api/v1/files/%s/%s", server, g->id, p->name);

        if (file_size(final_path) == p->size) continue;   /* già fatto */

        uint64_t have = file_size(tmp_path);
        if (have > p->size) { unlink(tmp_path); have = 0; }
        if (have < p->size) {
            int dl = http_download(url, tmp_path, have, p->size, cb, user);
            if (dl == -2) return INST_CANCELLED;
            if (dl != 0) return INST_DOWNLOAD_FAILED;
        }

        if (file_size(tmp_path) != p->size) return INST_DOWNLOAD_FAILED;
        unlink(final_path);
        if (rename(tmp_path, final_path) != 0) return INST_DOWNLOAD_FAILED;
    }

    /* TODO: scaricare la copertina in <root>wbfs/../images/<ID>.png
     *       (cartella delle copertine di USB Loader GX, da verificare). */
    storage_refresh_free(dev);
    return INST_OK;
}
