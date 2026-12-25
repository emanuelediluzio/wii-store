#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <fat.h>
#include <sdcard/wiisd_io.h>
#include <ogc/usbstorage.h>
#include "storage.h"
#include "dbg.h"

char storage_report[160];

static const DISC_INTERFACE *iface[DEV_COUNT] = { &__io_wiisd, &__io_usbstorage };
static const char *names[DEV_COUNT] = { "sd", "usb" };
static const char *roots[DEV_COUNT] = { "sd:/", "usb:/" };

int storage_init(ws_storage_t devs[DEV_COUNT], bool usb_expected)
{
    int n = 0;
    storage_report[0] = 0;
    for (int i = 0; i < DEV_COUNT; i++) {
        devs[i].id = (ws_device_t)i;
        devs[i].name = names[i];
        devs[i].root = roots[i];
        devs[i].mounted = false;
        devs[i].total_bytes = devs[i].free_bytes = 0;
        /* Give a slow USB drive time to spin up when it is the only drive, and longer
           when Wii Store was started from it (the channel reloads IOS just before). */
        int attempts = i != DEV_USB ? 1 : usb_expected ? 40 : !n ? 10 : 1;
        int started = 0, seen = 0, tries = 0;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            if (attempt) usleep(500000);
            tries++;
            bool up = iface[i]->startup(), in = up && iface[i]->isInserted();
            started += up;
            seen += in;
            if (!in || !fatMountSimple(names[i], iface[i])) continue;
            devs[i].mounted = true;
            storage_refresh_free(&devs[i]);
            n++;
            break;
        }
        /* Shown when no drive mounts, so a failure on a real console says where it stopped. */
        size_t len = strlen(storage_report);
        snprintf(storage_report + len, sizeof storage_report - len, "%s%s: %d tries, started %d, drive %d, mounted %d",
                 i ? "\n" : "", names[i], tries, started, seen, devs[i].mounted);
        dbg("storage %s tries %d started %d seen %d mounted %d", names[i], tries, started, seen, devs[i].mounted);
    }
    return n;
}

void storage_refresh_free(ws_storage_t *dev)
{
    struct statvfs s;
    dev->total_bytes = dev->free_bytes = 0;
    if (dev->mounted && statvfs(dev->root, &s) == 0) {
        uint64_t unit=s.f_frsize?s.f_frsize:s.f_bsize;
        dev->free_bytes = unit * s.f_bavail;
        dev->total_bytes = unit * s.f_blocks;
    }
}

void storage_shutdown(void)
{
    /* Unmount and release the drives, or the next loader finds the USB port busy. */
    for (int i = 0; i < DEV_COUNT; i++) {
        fatUnmount(names[i]);
        iface[i]->shutdown();
    }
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

int storage_game_path(const ws_storage_t *dev, const char *title,
                     const char *game_id, const char *platform,
                     char *out, int out_len)
{
    char safe[65];
    storage_sanitize(title, safe, sizeof(safe));

    bool is_gc = (platform && strcmp(platform, "gamecube") == 0);
    char base[48];
    snprintf(base, sizeof(base), "%s%s", dev->root, is_gc ? "games" : "wbfs");
    return snprintf(out, out_len, "%s/%s [%s]", base, safe, game_id) >= out_len ? -1 : 0;
}

int storage_game_dir(const ws_storage_t *dev,const char *title,const char *game_id,
                     const char *platform,char *out,int out_len)
{
    if(storage_game_path(dev,title,game_id,platform,out,out_len)) return -1;
    char *slash=strrchr(out,'/');
    *slash=0;
    mkdir(out,0777);
    *slash='/';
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

int storage_cheats_path(const ws_storage_t *dev, const char *game_id,
                        char *out, int out_len)
{
    char dir[96];
    snprintf(dir, sizeof(dir), "%stxtcodes", dev->root);
    mkdir(dir, 0777);
    snprintf(out, out_len, "%s/%s.txt", dir, game_id);
    return 0;
}

static uint64_t dir_size_bytes(const char *path)
{
    DIR *d = opendir(path);
    if (!d) return 0;
    uint64_t sum = 0;
    struct dirent *e;
    char sub[512];
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
        struct stat st;
        if (stat(sub, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) sum += dir_size_bytes(sub);
        else sum += (uint64_t)st.st_size;
    }
    closedir(d);
    return sum;
}

static void extract_bracket_id(const char *folder, char *id_out, char *name_out, size_t nsz)
{
    id_out[0] = '\0';
    const char *lb = strrchr(folder, '[');
    const char *rb = lb ? strchr(lb, ']') : NULL;
    if (lb && rb && (rb - lb - 1) == 6) {
        memcpy(id_out, lb + 1, 6);
        id_out[6] = '\0';
        size_t len = (size_t)(lb - folder);
        while (len > 0 && folder[len - 1] == ' ') len--;
        if (len >= nsz) len = nsz - 1;
        memcpy(name_out, folder, len);
        name_out[len] = '\0';
    } else {
        snprintf(name_out, nsz, "%.*s", (int)nsz - 1, folder);
    }
}

static void scan_installed_folder(const char *parent, const char *platform,
                                  ws_installed_t **arr, int *cnt, int *cap)
{
    DIR *d = opendir(parent);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[256];
        if (snprintf(full, sizeof(full), "%s/%s", parent, e->d_name) >= (int)sizeof(full)) continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        if (!strcmp(platform, "app")) {
            if (!strcasecmp(e->d_name, "wii-store")) continue;
            char executable[280];
            snprintf(executable, sizeof executable, "%s/boot.dol", full);
            if (stat(executable, &st) || !S_ISREG(st.st_mode)) {
                snprintf(executable, sizeof executable, "%s/boot.elf", full);
                if (stat(executable, &st) || !S_ISREG(st.st_mode)) continue;
            }
        }
        if (*cnt == *cap) {
            int ncap = *cap ? *cap * 2 : 16;
            ws_installed_t *na = realloc(*arr, (size_t)ncap * sizeof(*na));
            if (!na) break;
            *arr = na;
            *cap = ncap;
        }
        ws_installed_t *item = &(*arr)[(*cnt)++];
        memset(item, 0, sizeof(*item));
        snprintf(item->platform, sizeof(item->platform), "%s", platform);
        snprintf(item->path, sizeof(item->path), "%s", full);
        if (strcmp(platform, "app") == 0) {
            snprintf(item->name, sizeof(item->name), "%.64s", e->d_name);
        } else {
            extract_bracket_id(e->d_name, item->id, item->name, sizeof(item->name));
        }
        /* Games hold a few files; apps can hold thousands (covers, themes), so their size
           is only measured when one is opened. */
        item->size_bytes = strcmp(platform, "app") ? dir_size_bytes(full) : 0;
    }
    closedir(d);
}

int storage_list_installed(const ws_storage_t *dev, ws_installed_t **out, int *count)
{
    *out = NULL;
    *count = 0;
    if (!dev->mounted) return -1;

    int cap = 0;
    char dir[96];
    snprintf(dir, sizeof(dir), "%swbfs", dev->root);
    scan_installed_folder(dir, "wii", out, count, &cap);
    snprintf(dir, sizeof(dir), "%sgames", dev->root);
    scan_installed_folder(dir, "gamecube", out, count, &cap);
    snprintf(dir, sizeof(dir), "%sapps", dev->root);
    scan_installed_folder(dir, "app", out, count, &cap);
    return 0;
}

static int rmdir_recursive(const char *path)
{
    DIR *d = opendir(path);
    if (!d) return -1;
    struct dirent *e;
    char sub[512];
    int rc = 0;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
        struct stat st;
        if (stat(sub, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (rmdir_recursive(sub) != 0) rc = -1;
        } else {
            if (unlink(sub) != 0) rc = -1;
        }
    }
    closedir(d);
    if (rmdir(path) != 0) rc = -1;
    return rc;
}

uint64_t storage_dir_size(const char *path) { return dir_size_bytes(path); }

int storage_delete_dir(ws_storage_t *dev, const char *dir_path)
{
    int rc = rmdir_recursive(dir_path);
    storage_refresh_free(dev);
    return rc;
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
