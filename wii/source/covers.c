#include "covers.h"
#include "http.h"
#include "paint.h"
#include <ogc/lwp.h>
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
#define BYTES (COVER_W * COVER_H * 2)
enum { EMPTY, WANTED, LOADING, PIXELS, READY, MISSING };

static u16 pixels[SLOTS][COVER_W * COVER_H] ATTRIBUTE_ALIGN(32);
static struct {
    char id[64]; /* game ID, or "@slug" for an Open Shop Channel icon */
    volatile int state;
    unsigned last;
    GXTexObj tex;
} slot[SLOTS];

static char dir[64], root[16];
static lwp_t worker = LWP_THREAD_NULL;
static volatile bool running;
static int net = -1; /* -1 not tried, 0 down, 1 up */
static u8 stack[48 * 1024] ATTRIBUTE_ALIGN(32);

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

static bool decode(u16 *dst, const u8 *png, int len, int ow, int oh)
{
    int w, h, n;
    u8 *rgba = stbi_load_from_memory(png, len, &w, &h, &n, 4);
    if (!rgba) return false;
    bool ok = w >= 16 && h >= 16;
    if (ok) tile(dst, rgba, w, h, ow, oh);
    stbi_image_free(rgba);
    return ok;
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

static bool load(const char *id, u16 *dst)
{
    char path[160];
    u8 *data = NULL;
    int len = 0;
    bool icon = id[0] == '@';
    int bytes = icon ? ICON_W * ICON_H * 2 : BYTES;
    char name[72];
    snprintf(name, sizeof name, "%s%s", icon ? "icon-" : "", icon ? id + 1 : id);
    /* Our own cache stores ready tiles, so reopening a page is instant. */
    snprintf(path, sizeof path, "%s/%s.tex", dir, name);
    FILE *f = fopen(path, "rb");
    if (f) {
        bool ok = (int)fread(dst, 1, bytes, f) == bytes;
        fclose(f);
        if (ok) return true;
    }
    bool ok = false;
    if (icon) {
        if (net < 0) net = http_init() == 0;
        char url[160];
        snprintf(url, sizeof url, "http://hbb1.oscwii.org/api/contents/%s/icon.png", id + 1);
        http_response_t res = {0};
        if (net && http_get(url, &res) == 0 && res.status == 200)
            ok = decode(dst, (const u8 *)res.body, (int)res.body_len, ICON_W, ICON_H);
        http_response_free(&res);
        goto save;
    }
    const char *gx[] = {"images/", "images/2D/", "wiiflow/covers/"};
    for (int i = 0; i < 3 && !ok; i++) {
        snprintf(path, sizeof path, "%s%s%s.png", root, gx[i], id);
        if (read_file(path, &data, &len)) {
            ok = decode(dst, data, len, COVER_W, COVER_H);
            free(data);
        }
    }
    if (!ok) {
        if (net < 0) net = http_init() == 0;
        if (net) {
            char list[16], *save = NULL;
            snprintf(list, sizeof list, "%s", regions(id[3]));
            for (char *r = strtok_r(list, " ", &save); r && !ok; r = strtok_r(NULL, " ", &save)) {
                char url[128];
                snprintf(url, sizeof url, "http://art.gametdb.com/wii/cover/%s/%s.png", r, id);
                http_response_t res = {0};
                if (http_get(url, &res) == 0 && res.status == 200)
                    ok = decode(dst, (const u8 *)res.body, (int)res.body_len, COVER_W, COVER_H);
                http_response_free(&res);
            }
        }
    }
save:
    if (ok) {
        mkdir(dir, 0777);
        snprintf(path, sizeof path, "%s/%s.tex", dir, name);
        if ((f = fopen(path, "wb"))) {
            fwrite(dst, 1, bytes, f);
            fclose(f);
        }
    }
    return ok;
}

static void *work(void *arg)
{
    (void)arg;
    while (running) {
        int pick = -1;
        for (int i = 0; i < SLOTS; i++)
            if (slot[i].state == WANTED && (pick < 0 || slot[i].last > slot[pick].last)) pick = i;
        if (pick < 0) { usleep(20000); continue; }
        slot[pick].state = LOADING;
        slot[pick].state = load(slot[pick].id, pixels[pick]) ? PIXELS : MISSING;
    }
    return NULL;
}

void covers_open(const char *r)
{
    snprintf(root, sizeof root, "%s", r);
    snprintf(dir, sizeof dir, "%sapps/wii-store/covers", r);
    mkdir(dir, 0777);
    if (worker != LWP_THREAD_NULL) return;
    running = true;
    if (LWP_CreateThread(&worker, work, NULL, stack, sizeof stack, 30) < 0) {
        worker = LWP_THREAD_NULL;
        running = false;
    }
}

static GXTexObj *lookup(const char *id, int w, int h)
{
    int pick = -1, old = -1;
    for (int i = 0; i < SLOTS; i++) {
        if (!strcmp(slot[i].id, id)) { pick = i; break; }
        if (slot[i].state != LOADING && (old < 0 || slot[i].last < slot[old].last)) old = i;
    }
    if (pick < 0) {
        if (old < 0) return NULL;
        pick = old;
        snprintf(slot[pick].id, sizeof slot[pick].id, "%s", id);
        slot[pick].state = WANTED;
    }
    slot[pick].last = ticks + 1;
    if (slot[pick].state == PIXELS) {
        texture(&slot[pick].tex, pixels[pick], w, h, GX_TF_RGB5A3);
        slot[pick].state = READY;
    }
    return slot[pick].state == READY ? &slot[pick].tex : NULL;
}

GXTexObj *box_cover(const char *id)
{
    if (!id || strlen(id) != 6 || worker == LWP_THREAD_NULL) return NULL;
    return lookup(id, COVER_W, COVER_H);
}

GXTexObj *app_icon(const char *slug)
{
    if (!slug || !*slug || strlen(slug) > 60 || strchr(slug, '/') || worker == LWP_THREAD_NULL) return NULL;
    char key[64];
    snprintf(key, sizeof key, "@%s", slug);
    return lookup(key, ICON_W, ICON_H);
}

void covers_close(void)
{
    if (worker == LWP_THREAD_NULL) return;
    running = false;
    LWP_JoinThread(worker, NULL);
    worker = LWP_THREAD_NULL;
}
