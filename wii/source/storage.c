#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <ogc/usbstorage.h>
#include "storage.h"

static const DISC_INTERFACE *iface[DEV_COUNT] = { &__io_wiisd, &__io_usbstorage };
static const char *names[DEV_COUNT] = { "sd", "usb" };
static const char *roots[DEV_COUNT] = { "sd:/", "usb:/" };

int storage_init(ws_storage_t devs[DEV_COUNT])
{
    int n = 0;
    for (int i = 0; i < DEV_COUNT; i++) {
        devs[i].id = (ws_device_t)i;
        devs[i].name = names[i];
        devs[i].root = roots[i];
        devs[i].mounted = false;
        devs[i].free_bytes = 0;
        /* TODO: i dischi USB lenti si svegliano tardi: riprovare per ~10 s.
         * TODO: USB Loader GX supporta anche partizioni NTFS/ext2 e WBFS
         *       "pure": qui solo FAT32 (libfat). Valutare libntfs. */
        if (iface[i]->startup() && iface[i]->isInserted() &&
            fatMountSimple(names[i], iface[i])) {
            devs[i].mounted = true;
            storage_refresh_free(&devs[i]);
            n++;
        }
    }
    return n;
}

void storage_refresh_free(ws_storage_t *dev)
{
    struct statvfs s;
    if (dev->mounted && statvfs(dev->root, &s) == 0)
        dev->free_bytes = (uint64_t)s.f_bsize * s.f_bfree;
}

void storage_shutdown(void)
{
    for (int i = 0; i < DEV_COUNT; i++)
        fatUnmount(names[i]);
}

void storage_sanitize(const char *in, char *out, int out_len)
{
    int j = 0;
    for (int i = 0; in[i] && j < out_len - 1; i++) {
        unsigned char c = (unsigned char)in[i];
        if (strchr("\\/:*?\"<>|", c) || c < 0x20) continue;
        out[j++] = (char)c;
    }
    while (j > 0 && (out[j - 1] == ' ' || out[j - 1] == '.')) j--;
    out[j] = '\0';
    if (j == 0) snprintf(out, out_len, "Game");
}

int storage_game_dir(const ws_storage_t *dev, const char *title,
                     const char *game_id, const char *platform,
                     char *out, int out_len)
{
    char safe[65];
    storage_sanitize(title, safe, sizeof(safe));

    bool is_gc = (platform && strcmp(platform, "gamecube") == 0);
    char base[48];
    snprintf(base, sizeof(base), "%s%s", dev->root, is_gc ? "games" : "wbfs");
    mkdir(base, 0777);

    snprintf(out, out_len, "%s/%s [%s]", base, safe, game_id);
    if (mkdir(out, 0777) != 0) {
        struct stat st;
        if (stat(out, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    }
    return 0;
}

int storage_cover_path(const ws_storage_t *dev, const char *game_id,
                       char *out, int out_len)
{
    char dir[96];
    snprintf(dir, sizeof(dir), "%sapps", dev->root);
    mkdir(dir, 0777);
    snprintf(dir, sizeof(dir), "%sapps/usbloader_gx", dev->root);
    mkdir(dir, 0777);
    snprintf(dir, sizeof(dir), "%sapps/usbloader_gx/images", dev->root);
    mkdir(dir, 0777);
    snprintf(out, out_len, "%s/%s.png", dir, game_id);
    return 0;
}

static bool check_dir_for_id(const char *parent, const char *tag, const char *file)
{
    char path[512];
    DIR *d = opendir(parent);
    if (!d) return false;
    struct dirent *e;
    bool found = false;
    while (!found && (e = readdir(d))) {
        if (!strstr(e->d_name, tag)) continue;
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s/%s", parent, e->d_name, file);
        found = stat(path, &st) == 0;
    }
    closedir(d);
    return found;
}

bool storage_game_installed(const ws_storage_t *dev, const char *game_id)
{
    char wbfs[48], games[48], tag[16], wbfs_file[24];
    snprintf(wbfs, sizeof(wbfs), "%swbfs", dev->root);
    snprintf(games, sizeof(games), "%sgames", dev->root);
    snprintf(tag, sizeof(tag), "[%s]", game_id);
    snprintf(wbfs_file, sizeof(wbfs_file), "%s.wbfs", game_id);
    return check_dir_for_id(wbfs, tag, wbfs_file) ||
           check_dir_for_id(games, tag, "game.iso");
}
