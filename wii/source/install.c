#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "install.h"
#include "ui.h"

#define SPACE_MARGIN (64ULL << 20)   /* 64 MiB di margine */

static uint64_t file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (uint64_t)st.st_size : 0;
}

static ws_install_result_t transfer(const char *server, ws_game_t *g,
                                 ws_storage_t *dev,
                                 http_progress_cb cb, void *user, bool manual)
{
    for (int i = 0; i < 6; i++)
        if (!isalnum((unsigned char)g->id[i])) return INST_SERVER_ERROR;
    /* 1. preparazione sul server */
    if (catalog_fetch_detail(server, g) != 0) return INST_SERVER_ERROR;
    if ((g->state == ST_NOT_PREPARED || g->state == ST_ERROR) && catalog_prepare(server, g) != 0)
        return INST_SERVER_ERROR;
    while (g->state == ST_PREPARING) {
        ui_message("Preparing %s on server... (B = cancel)", g->title);
        for (int i = 0; i < 20; i++) {
            if (ui_poll_button() == BTN_B) return INST_CANCELLED;
            usleep(100000);
        }
        if (catalog_fetch_detail(server, g) != 0) return INST_SERVER_ERROR;
    }
    if (g->state != ST_READY || g->part_count == 0) return INST_PREPARE_FAILED;

    /* Validate names before using any part as a FAT path. */
    bool gc = !strcmp(g->platform, "gamecube");
    if (gc && g->part_count != 1) return INST_PREPARE_FAILED;
    char dir[256];
    if (storage_game_path(dev, g->title, g->id, g->platform, dir, sizeof(dir)) != 0)
        return INST_DOWNLOAD_FAILED;
    uint64_t need = 0,total=0;
    for (int i = 0; i < g->part_count; i++) {
        const ws_part_t *part = &g->parts[i];
        char expected[24], path[320];
        if (gc) strcpy(expected, "game.iso");
        else if (!i) snprintf(expected, sizeof(expected), "%s.wbfs", g->id);
        else snprintf(expected, sizeof(expected), "%s.wbf%d", g->id, i);
        if (strcmp(part->name, expected) || !part->size || part->size > UINT32_MAX)
            return INST_PREPARE_FAILED;
        total+=part->size;
        snprintf(path, sizeof(path), "%s/%s", dir, expected);
        if (file_size(path) == part->size) continue;
        strcat(path, ".part");
        uint64_t have = file_size(path);
        need += have <= part->size ? part->size - have : part->size;
    }
    storage_refresh_free(dev);
    if (manual && !ui_space(dev, total, need, SPACE_MARGIN)) return INST_CANCELLED;
    if (need && dev->free_bytes < need + SPACE_MARGIN) return INST_NO_SPACE;
    if (storage_game_dir(dev,g->title,g->id,g->platform,dir,sizeof dir)) return INST_DOWNLOAD_FAILED;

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

    install_cover(server, dev, g->id, false);
    storage_refresh_free(dev);
    return INST_OK;
}

ws_install_result_t install_game(const char *server,ws_game_t *g,ws_storage_t *dev,http_progress_cb cb,void *user)
{
    return transfer(server,g,dev,cb,user,false);
}
ws_install_result_t install_interactive(const char *server,ws_game_t *g,ws_storage_t *dev)
{
    ws_install_result_t result=transfer(server,g,dev,ui_progress,NULL,true);
    storage_refresh_free(dev);
    return result;
}

int install_cover(const char *server, const ws_storage_t *dev,
                  const char *id, bool refresh)
{
    char dest[256], tmp[272], url[256], old[272];
    for (int i = 0; i < 6; i++)
        if (!isalnum((unsigned char)id[i])) return -1;
    if (storage_cover_path(dev, id, dest, sizeof(dest))) return -1;
    snprintf(tmp, sizeof(tmp), "%s.part", dest);
    snprintf(old, sizeof(old), "%s.old", dest);
    snprintf(url, sizeof(url), "%s/api/v1/covers/%s.png%s", server, id,
             refresh ? "?refresh=1" : "");
    if (http_download(url, tmp, 0, 0, NULL, NULL) || !file_size(tmp)) {
        unlink(tmp);
        return -1;
    }
    bool exists = file_size(dest) > 0;
    if (exists && rename(dest, old)) { unlink(tmp); return -1; }
    if (rename(tmp, dest)) {
        if (exists) rename(old, dest);
        return -1;
    }
    if (exists) unlink(old);
    return 0;
}
