#include "stats.h"
#include "http.h"
#include <gccore.h>
#include <ogc/isfs.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_STATS 256
static ws_stat_t games[MAX_STATS];
static int count;
static char path[64];
static uint64_t playrec_seen; /* ticks_boot of the last imported play_rec.dat */

static void save(void)
{
    if (!path[0]) return;
    char tmp[72];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "#playrec %llu\n", (unsigned long long)playrec_seen);
    for (int i = 0; i < count; i++) {
        ws_stat_t *s = &games[i];
        fprintf(f, "%s|%d|%u|%llu|%llu|%s|%s\n", s->id, s->rating, s->sessions,
                (unsigned long long)s->seconds, (unsigned long long)s->last, s->title, s->platform);
    }
    fclose(f);
    remove(path);
    rename(tmp, path);
}

static ws_stat_t *entry(const char *id, bool create)
{
    if (!id || strlen(id) != 6) return NULL;
    for (int i = 0; i < count; i++)
        if (!strcmp(games[i].id, id)) return &games[i];
    if (!create || count >= MAX_STATS) return NULL;
    ws_stat_t *s = &games[count++];
    memset(s, 0, sizeof *s);
    snprintf(s->id, sizeof s->id, "%s", id);
    return s;
}

static void fill(ws_stat_t *s, const char *title, const char *platform)
{
    if (title && *title) {
        /* Keep plain ASCII without separators so the line format stays valid. */
        int j = 0;
        for (const char *p = title; *p && j < 64; p++) {
            if (p[0] == ' ' && p[1] == '[') break; /* drop " [RMCP01]" */
            if (*p >= 32 && *p < 127 && *p != '|') s->title[j++] = *p;
        }
        while (j && s->title[j - 1] == ' ') j--;
        s->title[j] = 0;
    }
    if (platform && (!strcmp(platform, "wii") || !strcmp(platform, "gamecube")))
        snprintf(s->platform, sizeof s->platform, "%s", platform);
    else if (platform && !strcmp(platform, "discwii"))
        snprintf(s->platform, sizeof s->platform, "wii");
    else if (platform && !strcmp(platform, "discgc"))
        snprintf(s->platform, sizeof s->platform, "gamecube");
}

/* Wii games record the running session in the System Menu's play_rec.dat (title ID and
 * boot/last-update timestamps, refreshed about every minute). See WiiBrew. */
static void import_playrec(void)
{
    static u8 rec[0x80] ATTRIBUTE_ALIGN(32);
    if (ISFS_Initialize() < 0) return;
    s32 fd = ISFS_Open("/title/00000001/00000002/data/play_rec.dat", ISFS_OPEN_READ);
    if (fd < 0) return;
    s32 n = ISFS_Read(fd, rec, sizeof rec);
    ISFS_Close(fd);
    if (n != (s32)sizeof rec) return;
    u32 sum = 0;
    for (int i = 1; i < 32; i++) sum += ((u32 *)rec)[i];
    if (sum != ((u32 *)rec)[0]) return;
    u64 boot, last;
    memcpy(&boot, rec + 0x54, 8);
    memcpy(&last, rec + 0x5c, 8);
    char id[7];
    memcpy(id, rec + 0x64, 6);
    id[6] = 0;
    if (!boot || last <= boot || boot == playrec_seen) return;
    ws_stat_t *s = entry(id, false);
    playrec_seen = boot;
    if (s) {
        u64 secs = (last - boot) / TB_TIMER_CLOCK / 1000;
        if (secs < 86400) s->seconds += secs;
    }
    save();
}

void stats_init(void)
{
    const char *dirs[] = {"sd:/apps/wii-store", "usb:/apps/wii-store"};
    for (int i = 0; i < 2 && !path[0]; i++)
        if (access(dirs[i], F_OK) == 0) snprintf(path, sizeof path, "%s/played.txt", dirs[i]);
    if (!path[0]) return;
    count = 0;
    FILE *f = fopen(path, "r");
    if (f) {
        char line[200];
        while (fgets(line, sizeof line, f) && count < MAX_STATS) {
            unsigned long long a = 0, b = 0;
            if (!strncmp(line, "#playrec ", 9)) {
                playrec_seen = strtoull(line + 9, NULL, 10);
                continue;
            }
            line[strcspn(line, "\r\n")] = 0;
            char *f2[7];
            int k = 0;
            for (char *p = line; k < 7;) {
                f2[k++] = p;
                char *sep = strchr(p, '|');
                if (!sep) break;
                *sep = 0;
                p = sep + 1;
            }
            if (k < 6 || strlen(f2[0]) != 6) continue;
            ws_stat_t *s = &games[count++];
            memset(s, 0, sizeof *s);
            snprintf(s->id, sizeof s->id, "%s", f2[0]);
            s->rating = atoi(f2[1]);
            if (s->rating < 0 || s->rating > 5) s->rating = 0;
            s->sessions = strtoul(f2[2], NULL, 10);
            a = strtoull(f2[3], NULL, 10);
            b = strtoull(f2[4], NULL, 10);
            s->seconds = a;
            s->last = b;
            fill(s, f2[5], k > 6 ? f2[6] : "");
        }
        fclose(f);
    }
    import_playrec();
}

ws_stat_t *stats_get(const char *id) { return entry(id, false); }

void stats_started(const char *id, const char *title, const char *platform)
{
    ws_stat_t *s = entry(id, true);
    if (!s) return;
    fill(s, title, platform);
    s->sessions++;
    s->last = (uint64_t)time(NULL);
    save();
}

void stats_rate(const char *id, const char *title, const char *platform, int stars)
{
    ws_stat_t *s = entry(id, true);
    if (!s) return;
    fill(s, title, platform);
    s->rating = stars < 0 ? 0 : stars > 5 ? 5 : stars;
    save();
}

void stats_summary(const ws_stat_t *s, char *out, int n)
{
    if (!s || !s->sessions) {
        snprintf(out, n, "Not played yet");
        return;
    }
    char t[32];
    if (!s->seconds)
        snprintf(t, sizeof t, "time not measured");
    else if (s->seconds < 3600)
        snprintf(t, sizeof t, "%llu min", (unsigned long long)(s->seconds + 59) / 60);
    else
        snprintf(t, sizeof t, "%llu h %llu min", (unsigned long long)s->seconds / 3600,
                 (unsigned long long)s->seconds % 3600 / 60);
    int w = s->sessions == 1 ? snprintf(out, n, "Played once   /   %s", t)
                             : snprintf(out, n, "Played %u times   /   %s", s->sessions, t);
    if (s->last && w > 0 && w < n) {
        time_t when = (time_t)s->last;
        struct tm *tm = gmtime(&when);
        if (tm) strftime(out + w, n - w, "   /   last %d %b %Y", tm);
    }
}

void stats_sync(const char *server)
{
    if (!server || !*server || !count) return;
    static char body[MAX_STATS * 110];
    int w = 0;
    for (int i = 0; i < count && w < (int)sizeof body - 120; i++) {
        ws_stat_t *s = &games[i];
        w += snprintf(body + w, sizeof body - w, "%s|%d|%u|%llu|%llu|%s|%s\n", s->id, s->rating,
                      s->sessions, (unsigned long long)s->seconds, (unsigned long long)s->last,
                      s->title, s->platform);
    }
    char url[200];
    snprintf(url, sizeof url, "%s/api/v1/stats", server);
    http_response_t r = {0};
    http_post(url, body, &r);
    http_response_free(&r);
}

ws_stat_t *stats_latest(void)
{
    ws_stat_t *best = NULL;
    for (int i = 0; i < count; i++)
        if (games[i].sessions && games[i].last && (!best || games[i].last > best->last)) best = &games[i];
    return best;
}
