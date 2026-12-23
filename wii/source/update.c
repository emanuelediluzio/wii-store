#include "update.h"
#include "homebrew.h"
#include "version.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define UPDATE_URL "http://wiistore-friends.emanuelediluzio0.workers.dev/v1/update"

/* 0.10.1 > 0.9.3: compare number by number. */
static int newer(const char *a, const char *b)
{
    for (;;) {
        char *ea, *eb;
        long x = strtol(a, &ea, 10), y = strtol(b, &eb, 10);
        if (x != y) return x > y;
        if (*ea != '.' || *eb != '.') return *ea == '.' && *eb != '.';
        a = ea + 1;
        b = eb + 1;
    }
}

bool update_check(char *version, int n, unsigned *size)
{
    http_response_t r = {0};
    bool ok = false;
    if (http_get(UPDATE_URL, &r) == 0 && r.status == 200 && r.body) {
        char v[24];
        unsigned s = 0;
        /* update.always on the drive offers the latest release even when it is not newer
           (to repair an installation, and to test updates). */
        bool always = !access("sd:/apps/wii-store/update.always", F_OK) || !access("usb:/apps/wii-store/update.always", F_OK);
        if (sscanf(r.body, "%23[0-9.]|%u", v, &s) == 2 && s > 1024 && (always || newer(v, WS_VERSION))) {
            snprintf(version, n, "%s", v);
            *size = s;
            ok = true;
        }
    }
    http_response_free(&r);
    return ok;
}

static void wipe(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char path[256];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat st;
        if (!stat(path, &st) && S_ISDIR(st.st_mode)) wipe(path);
        else remove(path);
    }
    closedir(d);
    rmdir(dir);
}

/* Moves one staged file over the live one: keep the old copy until the new one is in place. */
static int replace(const char *from, const char *to)
{
    char old[256];
    snprintf(old, sizeof old, "%s.old", to);
    remove(old);
    bool had = access(to, F_OK) == 0;
    if (had && rename(to, old)) return -1;
    if (rename(from, to)) {
        if (had) rename(old, to);
        return -1;
    }
    remove(old);
    return 0;
}

int update_install(const char *root, unsigned size, http_progress_cb cb, void *user)
{
    char stage[96], zip[128], url[128];
    snprintf(stage, sizeof stage, "%sapps/wii-store/update/", root);
    snprintf(zip, sizeof zip, "%sapps/wii-store/update.zip", root);
    snprintf(url, sizeof url, "%s/wii-store.zip", UPDATE_URL);
    wipe(stage);
    remove(zip);
    int rc = http_download(url, zip, 0, size, cb, user);
    if (rc) {
        remove(zip);
        return rc == -2 ? -2 : -1;
    }
    /* Everything is unpacked and checked first; nothing live changes if that fails. */
    rc = homebrew_unzip(zip, stage, "wii-store");
    remove(zip);
    char src[192], dst[160];
    snprintf(src, sizeof src, "%sapps/wii-store/boot.dol", stage);
    if (rc || access(src, F_OK)) {
        wipe(stage);
        return -1;
    }
    snprintf(src, sizeof src, "%sapps/wii-store", stage);
    DIR *d = opendir(src);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "boot.dol")) continue;
        char from[256];
        snprintf(from, sizeof from, "%s/%s", src, e->d_name);
        snprintf(dst, sizeof dst, "%sapps/wii-store/%s", root, e->d_name);
        struct stat st;
        if (!stat(from, &st) && !S_ISDIR(st.st_mode)) replace(from, dst);
    }
    if (d) closedir(d);
    char from[256];
    snprintf(from, sizeof from, "%s/boot.dol", src);
    snprintf(dst, sizeof dst, "%sapps/wii-store/boot.dol", root);
    rc = replace(from, dst);
    wipe(stage);
    return rc;
}
