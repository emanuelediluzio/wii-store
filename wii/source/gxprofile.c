#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "play.h"

static const char *gx_root(void)
{
    return access("sd:/apps/usbloader_gx/boot.dol", F_OK) == 0 ? "sd:/apps/usbloader_gx"
                                                               : "usb:/apps/usbloader_gx";
}

const char *open_gx(const ws_storage_t *dev)
{
    ws_installed_t gx = {0};
    strcpy(gx.platform, "app");
    strcpy(gx.name, "usbloader_gx");
    strcpy(gx.path, gx_root());
    return play_installed(&gx, dev);
}

void gx_profile(const char *id, char *out, int n)
{
    const char *names[] = {"Off", "No SSL", "Wiimmfi", "AltWFC", "Custom"};
    char path[128], line[256];
    int mode = -1;
    snprintf(path, sizeof path, "%s/GXGlobal.cfg", gx_root());
    FILE *f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof line, f))
            if (sscanf(line, " PrivateServer = %d", &mode) == 1)
                break;
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/GXGameSettings.cfg", gx_root());
    f = fopen(path, "r");
    char *buf = malloc(20480);
    bool override = false;
    if (f && buf)
        while (fgets(buf, 20480, f)) {
            if (strncmp(buf, "game:", 5) || strncasecmp(buf + 5, id, 6) || buf[11] != ' ')
                continue;
            char *p = strstr(buf, "PrivateServer:");
            int v;
            if (p && sscanf(p, "PrivateServer:%d", &v) == 1 && v >= 0) {
                mode = v;
                override = true;
            }
            break;
        }
    if (f)
        fclose(f);
    free(buf);
    snprintf(out, n, "GX %s server  /  %s", override ? "game" : "global",
             mode >= 0 && mode < 5 ? names[mode] : "Check settings");
}

// GX stores per-title overrides on one line. Keep all other fields intact and
// retain the previous configuration on disk until the next successful edit.
#include <errno.h>
#include <ctype.h>
static bool write_profile(const char *id, int mode, FILE *src, FILE *out)
{
    char *line = malloc(20480);
    if (!line)
        return false;
    bool found = false, valid = !src, ok = true;
    if (!src)
        fprintf(out, "# USB Loader GX R1031 - Individual game settings file\n");
    while (src && fgets(line, 20480, src)) {
        size_t n = strlen(line);
        if (n == 20479 && line[n - 1] != '\n') {
            ok = false;
            break;
        }
        char *header = strstr(line, "USB Loader GX R");
        if (header && atoi(header + strlen("USB Loader GX R")) >= 1031)
            valid = true;
        if (strncasecmp(line, "game:", 5) || strncasecmp(line + 5, id, 6) || line[11] != ' ') {
            fputs(line, out);
            if (n && line[n - 1] != '\n')
                fputc('\n', out);
            continue;
        }
        if (found || !strchr(line, '=')) {
            ok = false;
            break;
        }
        found = true;
        char *field = strstr(line, "PrivateServer:");
        if (field) {
            char *end = strchr(field, ';');
            if (!end || strstr(end, "PrivateServer:")) {
                ok = false;
                break;
            }
            *field = 0;
            fprintf(out, "%sPrivateServer:%d%s", line, mode, end);
        } else {
            line[strcspn(line, "\r\n")] = 0;
            fprintf(out, "%s PrivateServer:%d;\n", line, mode);
        }
    }
    free(line);
    if (!found)
        fprintf(out, "game:%s = PrivateServer:%d;\n", id, mode);
    return ok && valid && (!src || !ferror(src)) && !ferror(out);
}

bool gx_set_server(const char *id, int mode)
{
    if (strlen(id) != 6 || (mode != 2 && mode != -1))
        return false;
    for (int i = 0; i < 6; i++)
        if (!isalnum((unsigned char)id[i]))
            return false;
    char path[128], tmp[144], old[144];
    snprintf(path, sizeof path, "%s/boot.dol", gx_root());
    if (access(path, F_OK))
        return false;
    snprintf(path, sizeof path, "%s/GXGameSettings.cfg", gx_root());
    snprintf(tmp, sizeof tmp, "%s.ws-tmp", path);
    snprintf(old, sizeof old, "%s.ws-bak", path);
    FILE *src = fopen(path, "rb");
    if (!src && (errno != ENOENT || !access(old, F_OK)))
        return false;
    FILE *out = fopen(tmp, "wb");
    bool ok = out && write_profile(id, mode, src, out);
    if (src)
        fclose(src);
    if (out && fclose(out))
        ok = false;
    if (!ok) {
        remove(tmp);
        return false;
    }
    if (src) {
        remove(old);
        if (rename(path, old)) {
            remove(tmp);
            return false;
        }
    }
    if (!rename(tmp, path))
        return true;
    if (src)
        rename(old, path);
    return false;
}
