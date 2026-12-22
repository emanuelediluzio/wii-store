#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>
#include "saves.h"
#include "http.h"
#include "ui.h"

void manage_save(const char *server, const ws_storage_t *dev, const ws_installed_t *game,
                 bool restore)
{
    bool gc = !strcmp(game->platform, "gamecube");
    char path[128], url[256], tmp[144], old[144];
    for (int i = 0; i < 6; i++)
        if (!isalnum((unsigned char)game->id[i])) {
            ui_message("Invalid game ID.");
            return;
        }
    if (gc)
        snprintf(path, sizeof(path), "%ssaves/%.4s.raw", dev->root, game->id);
    else
        snprintf(path, sizeof(path), "sd:/private/wii/title/%.4s/data.bin", game->id);
    snprintf(url, sizeof(url), "%s/api/v1/saves/%s/%s", server, game->platform, game->id);
    struct stat st;
    bool exists = stat(path, &st) == 0;
    if (!restore) {
        if (!exists || st.st_size <= 0 || st.st_size > (64 << 20)) {
            ui_message("No supported save at %s.\n%s", path,
                       gc ? "Use a per-game Nintendont card."
                          : "Copy the save to SD in Wii Data Management first.");
            return;
        }
        ui_message("Backing up %s ...", path);
        if (!http_upload(url, path, st.st_size))
            ui_message("Backup stored on PC. Local save unchanged.");
        else
            ui_message("Backup failed. Keep your local copy.");
        return;
    }
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    snprintf(old, sizeof(old), "%s.previous", path);
    if (stat(old, &st) == 0) {
        ui_message("Move the previous backup to safety first:\n%s", old);
        return;
    }
    ui_message("Restore latest PC backup to %s?\n%s\nA = restore, any other button = cancel", path,
               exists ? "Current file will be kept as .previous" : "");
    if (ui_wait_button() != BTN_A)
        return;
    for (char *p = strchr(path, '/') + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = 0;
        mkdir(path, 0777);
        *p = '/';
    }
    if (http_download(url, tmp, 0, 0, ui_progress, NULL) || stat(tmp, &st) || st.st_size <= 0 ||
        st.st_size > (64 << 20)) {
        unlink(tmp);
        ui_message("No complete backup downloaded. Local save unchanged.");
        return;
    }
    if (exists && rename(path, old)) {
        unlink(tmp);
        ui_message("Could not preserve the current save. Restore cancelled.");
        return;
    }
    if (rename(tmp, path)) {
        if (exists && rename(old, path))
            ui_message("Recover your original save from %s", old);
        else
            ui_message("Restore failed. Local save unchanged.");
        return;
    }
    ui_message("%s",
               gc ? "Memory card restored." : "Restored to SD. Import with Wii Data Management.");
}

bool copy_disc(const char *server, const ws_installed_t *game)
{
    bool gc = !strcmp(game->platform, "gamecube");
    char paths[4][288], url[384];
    uint64_t sizes[4], total = 0;
    int count = 0;
    snprintf(url, sizeof url, "%s/api/v1/incoming/%s/%s/", server, game->platform, game->id);
    for (int i = 0; i < (gc ? 1 : 4); i++) {
        if (gc)
            snprintf(paths[i], 288, "%s/game.iso", game->path);
        else if (i)
            snprintf(paths[i], 288, "%s/%s.wbf%d", game->path, game->id, i);
        else
            snprintf(paths[i], 288, "%s/%s.wbfs", game->path, game->id);
        struct stat st;
        if (stat(paths[i], &st) || !S_ISREG(st.st_mode) || st.st_size <= 0)
            break;
        sizes[i] = st.st_size;
        total += sizes[i];
        count++;
        snprintf(url + strlen(url), sizeof url - strlen(url), "%s%llu", i ? "," : "",
                 (unsigned long long)sizes[i]);
    }
    if (!count || total != game->size_bytes) {
        ui_message(
            "Unexpected files or missing disc parts.\nKeep this folder and copy it manually.");
        return false;
    }
    http_response_t r = {0};
    ui_message("Checking computer storage...");
    int rc = http_get(url, &r);
    int status = r.status;
    http_response_free(&r);
    if (rc || status != 200) {
        ui_message("%s", status == 409 ? "Backup already exists. Local game kept."
                         : status == 507
                             ? "Not enough space on the computer."
                             : "Allow game backups on your computer,\nthen restart sharing.");
        return false;
    }
    rc = http_send_disc(url, paths, sizes, count, total, ui_progress);
    if (rc)
        ui_message("%s", rc == -2 ? "Cancelled. Local game kept."
                                  : "Could not verify the backup. Local game kept.");
    return rc == 0;
}
