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
/* A field by its whole name: "ios:" must not match inside "autoios:". */
static char *find_field(char *line, const char *name)
{
    size_t n = strlen(name);
    for (char *p = line; (p = strstr(p, name)); p += n)
        if (p[n] == ':' && p > line && (p[-1] == ' ' || p[-1] == ';' || p[-1] == '='))
            return p;
    return NULL;
}

static bool write_profile(const char *id, const char *name, int value, FILE *src, FILE *out)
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
        char *field = find_field(line, name);
        if (field) {
            char *end = strchr(field, ';');
            if (!end || find_field(end, name)) {
                ok = false;
                break;
            }
            *field = 0;
            fprintf(out, "%s%s:%d%s", line, name, value, end);
        } else {
            line[strcspn(line, "\r\n")] = 0;
            fprintf(out, "%s %s:%d;\n", line, name, value);
        }
    }
    free(line);
    if (!found)
        fprintf(out, "game:%s = %s:%d;\n", id, name, value);
    return ok && valid && (!src || !ferror(src)) && !ferror(out);
}

static bool set_field(const char *id, const char *name, int value)
{
    if (strlen(id) != 6)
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
    bool ok = out && write_profile(id, name, value, src, out);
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

bool gx_set_server(const char *id, int mode)
{
    /* a custom address is set in GX itself */
    return mode >= -1 && mode <= 3 && set_field(id, "PrivateServer", mode);
}

/* Which IOS runs this game: ios is the slot, autoios 1 uses it and 0 lets GX pick; -1 both as in
   GX's own settings. */
bool gx_set_ios(const char *id, int ios, int autoios)
{
    return set_field(id, "ios", ios) && set_field(id, "autoios", autoios);
}

void gx_get_ios(const char *id, int *ios, int *autoios)
{
    *ios = *autoios = -1;
    char path[128];
    snprintf(path, sizeof path, "%s/GXGameSettings.cfg", gx_root());
    FILE *f = fopen(path, "r");
    char *line = malloc(20480);
    while (f && line && fgets(line, 20480, f)) {
        if (strncasecmp(line, "game:", 5) || strncasecmp(line + 5, id, 6) || line[11] != ' ') continue;
        char *p = find_field(line, "ios"), *q = find_field(line, "autoios");
        if (p) *ios = atoi(p + 4);
        if (q) *autoios = atoi(q + 8);
        break;
    }
    if (f) fclose(f);
    free(line);
}

/* ---- Back to Wii Store after a game ----------------------------------------------------
   USB Loader GX can patch a game so that leaving it starts a channel ("Return to" in its
   loader settings, saved as returnTo = <lower title ID in hex> in GXGlobal.cfg). The Wii
   Store channel (00010001-WSTQ) starts Wii Store again, so pointing GX at it brings you back. */
#ifndef WS_HOST_TEST
#include <ogc/es.h>
#define WS_CHANNEL 0x0001000157535451ULL

bool ws_channel_installed(void)
{
    u32 size = 0;
    return ES_GetStoredTMDSize(WS_CHANNEL, &size) >= 0 && size > 0;
}

#endif

/* 1 when GX already returns to Wii Store, 0 when not, -1 when GX is not there. */
int gx_return_state(void)
{
    char path[128], line[256];
    snprintf(path, sizeof path, "%s/boot.dol", gx_root());
    if (access(path, F_OK)) return -1;
    snprintf(path, sizeof path, "%s/GXGlobal.cfg", gx_root());
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int on = 0;
    char value[32];
    while (fgets(line, sizeof line, f))
        if (sscanf(line, " returnTo = %31s", value) == 1) on = !strcasecmp(value, "57535451");
    fclose(f);
    return on;
}

/* Sets or clears GX's returnTo, keeping every other line; the old file stays as .ws-bak. */
bool gx_set_return(bool on)
{
    char path[128], tmp[144], old[144], line[512];
    snprintf(path, sizeof path, "%s/boot.dol", gx_root());
    if (access(path, F_OK)) return false;
    snprintf(path, sizeof path, "%s/GXGlobal.cfg", gx_root());
    snprintf(tmp, sizeof tmp, "%s.ws-tmp", path);
    snprintf(old, sizeof old, "%s.ws-bak", path);
    FILE *src = fopen(path, "r"), *out = fopen(tmp, "w");
    if (!out) {
        if (src) fclose(src);
        return false;
    }
    bool done = false;
    while (src && fgets(line, sizeof line, src)) {
        char key[16];
        if (sscanf(line, " %15[A-Za-z]", key) == 1 && !strcmp(key, "returnTo")) {
            if (!done) fprintf(out, "returnTo = %s\n", on ? "57535451" : "");
            done = true;
            continue;
        }
        fputs(line, out);
        size_t n = strlen(line);
        if (n && line[n - 1] != '\n') fputc('\n', out);
    }
    if (!done) fprintf(out, "returnTo = %s\n", on ? "57535451" : "");
    bool ok = !ferror(out) && (!src || !ferror(src));
    if (src) fclose(src);
    if (fclose(out)) ok = false;
    if (!ok) { remove(tmp); return false; }
    if (src) {
        remove(old);
        if (rename(path, old)) { remove(tmp); return false; }
    }
    if (!rename(tmp, path)) return true;
    if (src) rename(old, path);
    return false;
}
