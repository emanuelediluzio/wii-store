#include "covers.h"
#include "http.h"
#include "paint.h"
#include <ogc/lwp.h>
#include <dirent.h>
#include <ogc/mutex.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

#define SLOTS 14
#define FRONT (COVER_W * COVER_H) /* pixels; the spine follows them */
#define TEXELS (FRONT + SPINE_W * COVER_H)
#define BYTES (TEXELS * 2)
/* Covers saved by 0.7.0 and older: front only. */
#define OLD_W 160
#define OLD_H 224
enum { EMPTY, WANTED, LOADING, PIXELS, READY, MISSING };

static u16 pixels[SLOTS][TEXELS] ATTRIBUTE_ALIGN(32);
static struct {
    char id[64]; /* game ID, or "@slug" for an Open Shop Channel icon */
    volatile int state;
    bool busy; /* a worker owns it: do not reuse it for another game */
    unsigned last;
    GXTexObj tex, spine;
} slot[SLOTS];

static char dir[64], root[16];
#define WORKERS 3 /* waiting for the server takes longer than the Wii's own work */
static lwp_t worker[WORKERS] = {LWP_THREAD_NULL, LWP_THREAD_NULL, LWP_THREAD_NULL};
static mutex_t guard = LWP_MUTEX_NULL; /* slots, the list below and the network state */
static char ahead[256][7];             /* games whose covers to fetch when nothing is on screen */
static int ahead_count, ahead_next;
static volatile bool look; /* list the games of a newly opened drive */
static char doing[WORKERS][64];
static volatile bool running;
static int net = -1; /* -1 not tried, 0 down, 1 up */
static u8 stack[WORKERS][48 * 1024] ATTRIBUTE_ALIGN(32);

/* RGBA rows to RGB5A3 4x4 tiles, scaled to ow x oh; see-through pixels keep their alpha. */
static void tile(u16 *dst, const u8 *rgba, int w, int h, int ow, int oh)
{
    for (int y = 0; y < oh; y += 4)
        for (int x = 0; x < ow; x += 4)
            for (int dy = 0; dy < 4; dy++)
                for (int dx = 0; dx < 4; dx++) {
                    int sx = (x + dx) * w / ow, sy = (y + dy) * h / oh;
                    const u8 *p = rgba + 4 * (sy * w + sx);
                    *dst++ = p[3] >= 224 ? 0x8000 | ((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3)
                                         : ((p[3] >> 5) << 12) | ((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4);
                }
}

/* Part of an RGBA picture (x0, pw wide, full height) to opaque RGB5A3 tiles, smoothly scaled. */
static void tile_part(u16 *dst, const u8 *rgba, int w, int h, float x0, float pw, int ow, int oh)
{
    for (int y = 0; y < oh; y += 4)
        for (int x = 0; x < ow; x += 4)
            for (int dy = 0; dy < 4; dy++)
                for (int dx = 0; dx < 4; dx++) {
                    float fx = x0 + (x + dx + .5f) * pw / ow - .5f, fy = (y + dy + .5f) * h / oh - .5f;
                    float lo = x0, hi = x0 + pw - 1;
                    fx = fx < lo ? lo : fx > hi ? hi : fx;
                    fy = fy < 0 ? 0 : fy > h - 1 ? h - 1 : fy;
                    int ix = (int)fx, iy = (int)fy;
                    int jx = ix + 1 < w ? ix + 1 : ix, jy = iy + 1 < h ? iy + 1 : iy;
                    float ax = fx - ix, ay = fy - iy;
                    const u8 *a = rgba + 4 * (iy * w + ix), *b = rgba + 4 * (iy * w + jx);
                    const u8 *c = rgba + 4 * (jy * w + ix), *d = rgba + 4 * (jy * w + jx);
                    int v[3];
                    for (int k = 0; k < 3; k++)
                        v[k] = (int)((a[k] * (1 - ax) + b[k] * ax) * (1 - ay) + (c[k] * (1 - ax) + d[k] * ax) * ay);
                    *dst++ = 0x8000 | ((v[0] >> 3) << 10) | ((v[1] >> 3) << 5) | (v[2] >> 3);
                }
}

/* Front and spine from a picture. A full cover is back, spine and front side by side,
   as GameTDB lays them out: 243 + 27 + 242 of 512. A plain front lends its left edge.
   The spine is cut a little inside its folds: scans are rarely exact. */
static void box_tiles(u16 *dst, const u8 *rgba, int w, int h)
{
    bool full = w > h;
    float spine = full ? w * 245.f / 512 : 0, front = full ? w * 270.f / 512 : 0;
    tile_part(dst, rgba, w, h, front, w - front, COVER_W, COVER_H);
    tile_part(dst + FRONT, rgba, w, h, spine, full ? w * 24.f / 512 : 1, SPINE_W, COVER_H);
}

static u8 *unpack(const u8 *png, int len, int *w, int *h)
{
    int n;
    u8 *rgba = stbi_load_from_memory(png, len, w, h, &n, 4);
    if (rgba && (*w < 16 || *h < 16)) { stbi_image_free(rgba); rgba = NULL; }
    return rgba;
}

static bool decode_icon(u16 *dst, const u8 *png, int len)
{
    int w, h;
    u8 *rgba = unpack(png, len, &w, &h);
    if (rgba) tile(dst, rgba, w, h, ICON_W, ICON_H);
    stbi_image_free(rgba);
    return rgba != NULL;
}

static bool decode_box(u16 *dst, const u8 *png, int len)
{
    int w, h;
    u8 *rgba = unpack(png, len, &w, &h);
    if (rgba) box_tiles(dst, rgba, w, h);
    stbi_image_free(rgba);
    return rgba != NULL;
}

static bool read_file(const char *path, u8 **data, int *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    *data = n > 0 && n < 4 << 20 ? malloc(n) : NULL;
    bool ok = *data && fread(*data, 1, n, f) == (size_t)n;
    fclose(f);
    if (!ok) { free(*data); *data = NULL; return false; }
    *len = (int)n;
    return true;
}

/* A cover kept by an older version, for when there is no network to get the full one. */
static bool old_cover(const char *path, u16 *dst)
{
    u8 *data = NULL, *rgba = NULL;
    int len = 0;
    if (!read_file(path, &data, &len)) return false;
    if (len == OLD_W * OLD_H * 2) rgba = malloc(OLD_W * OLD_H * 4);
    if (rgba) {
        const u16 *t = (const u16 *)data;
        for (int y = 0; y < OLD_H; y += 4)
            for (int x = 0; x < OLD_W; x += 4)
                for (int i = 0; i < 16; i++) {
                    u16 c = *t++;
                    u8 *q = rgba + 4 * ((y + i / 4) * OLD_W + x + i % 4);
                    q[0] = (c >> 10 & 31) << 3; q[1] = (c >> 5 & 31) << 3; q[2] = (c & 31) << 3; q[3] = 255;
                }
        box_tiles(dst, rgba, OLD_W, OLD_H);
    }
    bool ok = rgba != NULL;
    free(rgba);
    free(data);
    return ok;
}

/* GameTDB regions to try for a game ID, the console's own language first. */
static const char *regions(char r)
{
    switch (r) {
    case 'E': case 'N': return "US EN";
    case 'J': return "JA US";
    case 'K': case 'Q': case 'T': return "KO US";
    case 'D': return "DE EN US";
    case 'F': return "FR EN US";
    case 'S': return "ES EN US";
    case 'I': return "IT EN US";
    case 'H': return "NL EN US";
    default: return "IT EN US";
    }
}

static bool online(void)
{
    LWP_MutexLock(guard);
    if (net < 0) net = http_init() == 0;
    LWP_MutexUnlock(guard);
    return net > 0;
}

/* Ready tiles kept on the drive: "<id>.box" for covers, "icon-<slug>.tex" for icons. */
static void kept_path(const char *id, char *out, int len)
{
    if (id[0] == '@') snprintf(out, len, "%s/icon-%s.tex", dir, id + 1);
    else snprintf(out, len, "%s/%s.box", dir, id);
}

static bool load_kept(const char *id, u16 *dst)
{
    char path[160];
    int bytes = id[0] == '@' ? ICON_W * ICON_H * 2 : BYTES;
    kept_path(id, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = (int)fread(dst, 1, bytes, f) == bytes;
    fclose(f);
    return ok;
}

static void keep(const char *id, const u16 *src)
{
    char path[160];
    int bytes = id[0] == '@' ? ICON_W * ICON_H * 2 : BYTES;
    kept_path(id, path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    bool ok = (int)fwrite(src, 1, bytes, f) == bytes;
    if (fclose(f) || !ok) unlink(path);
}

static bool find_icon(const char *id, u16 *dst)
{
    char url[160];
    snprintf(url, sizeof url, "http://hbb1.oscwii.org/api/contents/%s/icon.png", id + 1);
    http_response_t res = {0};
    bool ok = online() && http_get_aside(url, &res, &running) == 0 && res.status == 200
              && decode_icon(dst, (const u8 *)res.body, (int)res.body_len);
    http_response_free(&res);
    if (ok) keep(id, dst);
    return ok;
}

/* A cover that is not on the drive yet. Full covers first, they have the spine; then plain
   fronts. Pictures of other loaders come before the network. */
static bool find_cover(const char *id, u16 *dst)
{
    const char *own = id;
    char base[7] = "";
    static const char *const local[2][3] = {{"images/full/", "wiiflow/boxcovers/", NULL},
                                            {"images/", "images/2D/", "wiiflow/covers/"}};
    static const char *const remote[2] = {"coverfull", "cover"};
    char path[160];
    /* A copy with a mod shows the cover of its original. */
    snprintf(path, sizeof path, "%s/%s.base", dir, id);
    FILE *note = fopen(path, "rb");
    if (note) {
        if (fread(base, 1, 6, note) == 6) id = base;
        fclose(note);
    }
    bool ok = false, sure = true; /* sure: no better cover was missed for lack of an answer */
    for (int kind = 0; kind < 2 && !ok && running; kind++) {
        for (int i = 0; i < 3 && local[kind][i] && !ok; i++) {
            u8 *data = NULL;
            int len = 0;
            snprintf(path, sizeof path, "%s%s%s.png", root, local[kind][i], id);
            if (read_file(path, &data, &len)) {
                ok = decode_box(dst, data, len);
                free(data);
            }
        }
        if (ok) break;
        if (!online()) { sure = false; continue; }
        char list[16], *next = NULL;
        snprintf(list, sizeof list, "%s", regions(id[3]));
        for (char *r = strtok_r(list, " ", &next); r && !ok && running; r = strtok_r(NULL, " ", &next)) {
            char url[128];
            snprintf(url, sizeof url, "http://art.gametdb.com/wii/%s/%s/%s.png", remote[kind], r, id);
            http_response_t res = {0};
            int rc = http_get_aside(url, &res, &running);
            if (rc == 0 && res.status == 200)
                ok = decode_box(dst, (const u8 *)res.body, (int)res.body_len);
            else if (rc != 0 || res.status != 404) sure = false;
            http_response_free(&res);
        }
        if (ok && kind == 0) sure = true;
    }
    if (!running && !ok) return false;
    if (ok && sure) keep(own, dst);
    if (!ok && sure) {
        /* No cover anywhere: remember, so it is not looked for ahead of time again. */
        snprintf(path, sizeof path, "%s/%s.none", dir, own);
        FILE *f = fopen(path, "wb");
        if (f) fclose(f);
    }
    return ok;
}

/* Fills slot i: at once from the drive, or with an old cover while the new one arrives. */
static void fill(int i, u16 *spare)
{
    char id[64], path[160];
    snprintf(id, sizeof id, "%s", slot[i].id);
    if (load_kept(id, pixels[i])) { slot[i].state = PIXELS; return; }
    if (id[0] == '@') { slot[i].state = find_icon(id, pixels[i]) ? PIXELS : MISSING; return; }
    snprintf(path, sizeof path, "%s/%s.tex", dir, id);
    bool shown = old_cover(path, pixels[i]);
    if (shown) slot[i].state = PIXELS;
    if (find_cover(id, spare)) {
        memcpy(pixels[i], spare, BYTES);
        slot[i].state = PIXELS;
    } else if (!shown) slot[i].state = running ? MISSING : WANTED;
}

/* The next job for worker me: a slot on screen, or else a cover to fetch ahead (-2). */
static int next_job(int me, char *id)
{
    int pick = -1;
    LWP_MutexLock(guard);
    doing[me][0] = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (slot[i].state != WANTED || (pick >= 0 && slot[i].last <= slot[pick].last)) continue;
        bool taken = false;
        for (int k = 0; k < WORKERS; k++) taken |= !strcmp(doing[k], slot[i].id);
        if (!taken) pick = i;
    }
    if (pick >= 0) {
        slot[pick].state = LOADING;
        slot[pick].busy = true;
        snprintf(doing[me], sizeof doing[me], "%s", slot[pick].id);
    } else if (me > 0 && ahead_next < ahead_count) { /* worker 0 stays free for the screen */
        snprintf(id, 7, "%s", ahead[ahead_next++]);
        pick = -2;
        for (int k = 0; k < WORKERS; k++) if (!strcmp(doing[k], id)) pick = -1;
        if (pick == -2) snprintf(doing[me], sizeof doing[me], "%s", id);
    }
    LWP_MutexUnlock(guard);
    return pick;
}

/* The games on the drive by their "[ID]" folder names: quick, so it can run behind the home screen. */
static void list_games(void)
{
    static const char *const folders[] = {"wbfs", "games"};
    for (int k = 0; k < 2; k++) {
        char path[80];
        snprintf(path, sizeof path, "%s%s", root, folders[k]);
        DIR *d = opendir(path);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            const char *tag = strrchr(e->d_name, '[');
            if (e->d_name[0] == '.' || !tag || strlen(tag) < 8 || tag[7] != ']') continue;
            LWP_MutexLock(guard);
            if (ahead_count < 256) snprintf(ahead[ahead_count++], 7, "%.6s", tag + 1);
            LWP_MutexUnlock(guard);
        }
        if (d) closedir(d);
    }
}

static void *work(void *arg)
{
    int me = (int)(intptr_t)arg;
    u16 *spare = malloc(BYTES);
    while (running && spare) {
        char id[7], path[160];
        if (me == 1 && look) { look = false; list_games(); }
        int job = next_job(me, id);
        if (job >= 0) {
            fill(job, spare);
            slot[job].busy = false;
        } else if (job == -2) {
            kept_path(id, path, sizeof path);
            bool have = access(path, F_OK) == 0;
            snprintf(path, sizeof path, "%s/%s.none", dir, id);
            if (!have && access(path, F_OK) != 0) find_cover(id, spare);
        } else usleep(20000);
    }
    free(spare);
    return NULL;
}

void covers_prepare(const ws_installed_t *items, int count)
{
    if (guard == LWP_MUTEX_NULL) return;
    LWP_MutexLock(guard);
    look = false;
    ahead_count = ahead_next = 0;
    for (int i = 0; i < count && ahead_count < 256; i++)
        if (strlen(items[i].id) == 6) snprintf(ahead[ahead_count++], 7, "%s", items[i].id);
    LWP_MutexUnlock(guard);
}

void covers_open(const char *r)
{
    if (strcmp(root, r)) { ahead_count = ahead_next = 0; look = true; }
    snprintf(root, sizeof root, "%s", r);
    snprintf(dir, sizeof dir, "%sapps/wii-store/covers", r);
    mkdir(dir, 0777);
    if (running) return;
    if (guard == LWP_MUTEX_NULL) LWP_MutexInit(&guard, true);
    running = true;
    int started = 0;
    for (int i = 0; i < WORKERS; i++) {
        doing[i][0] = 0;
        if (LWP_CreateThread(&worker[i], work, (void *)(intptr_t)i, stack[i], sizeof stack[i], 30) < 0)
            worker[i] = LWP_THREAD_NULL;
        else started++;
    }
    if (!started) running = false;
}

static GXTexObj *lookup(const char *id, int w, int h)
{
    static unsigned calls; /* the last one asked for is drawn on top: it loads first */
    int pick = -1, old = -1;
    LWP_MutexLock(guard);
    for (int i = 0; i < SLOTS; i++) {
        if (!strcmp(slot[i].id, id)) { pick = i; break; }
        if (!slot[i].busy && (old < 0 || slot[i].last < slot[old].last)) old = i;
    }
    if (pick < 0 && old >= 0) {
        pick = old;
        snprintf(slot[pick].id, sizeof slot[pick].id, "%s", id);
        slot[pick].state = WANTED;
    }
    if (pick >= 0) slot[pick].last = ++calls;
    LWP_MutexUnlock(guard);
    if (pick < 0) return NULL;
    if (slot[pick].state == PIXELS) {
        slot[pick].state = READY; /* first: a worker may already have a better picture */
        texture(&slot[pick].tex, pixels[pick], w, h, GX_TF_RGB5A3);
        if (*id != '@') texture(&slot[pick].spine, pixels[pick] + FRONT, SPINE_W, COVER_H, GX_TF_RGB5A3);
    }
    return slot[pick].state == READY ? &slot[pick].tex : NULL;
}

GXTexObj *box_cover(const char *id)
{
    if (!id || strlen(id) != 6 || !running) return NULL;
    return lookup(id, COVER_W, COVER_H);
}

GXTexObj *box_spine(const char *id)
{
    if (!box_cover(id)) return NULL;
    for (int i = 0; i < SLOTS; i++)
        if (!strcmp(slot[i].id, id)) return &slot[i].spine;
    return NULL;
}

u32 box_case(const char *id, u32 usual)
{
    if (!box_spine(id)) return usual;
    for (int i = 0; i < SLOTS; i++) {
        if (strcmp(slot[i].id, id)) continue;
        /* A red spine nearly everywhere means a red case. */
        const u16 *p = pixels[i] + FRONT;
        int red = 0, n = SPINE_W * COVER_H;
        for (int k = 0; k < n; k += 16)
            red += (p[k] >> 10 & 31) > 18 && (p[k] >> 5 & 31) < 8 && (p[k] & 31) < 8;
        return red * 16 > n * 3 / 5 ? 0xd8101cff : usual;
    }
    return usual;
}

GXTexObj *app_icon(const char *slug)
{
    if (!slug || !*slug || strlen(slug) > 60 || strchr(slug, '/') || !running) return NULL;
    char key[64];
    snprintf(key, sizeof key, "@%s", slug);
    return lookup(key, ICON_W, ICON_H);
}

void covers_close(void)
{
    if (!running) return;
    running = false;
    for (int i = 0; i < WORKERS; i++) {
        if (worker[i] != LWP_THREAD_NULL) LWP_JoinThread(worker[i], NULL);
        worker[i] = LWP_THREAD_NULL;
    }
}
