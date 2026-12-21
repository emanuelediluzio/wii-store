#include "artwork.h"
#include "http.h"
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <stdio.h>
#include <string.h>

#define SLOTS 14
#define W 176
#define H 240
static u16 pixels[SLOTS][W * H] ATTRIBUTE_ALIGN(32);
static struct {
    char id[32];
    unsigned last, retry;
    bool ready;
    GXTexObj tex;
} cache[SLOTS];

// One in-flight request. The worker never references a catalog, GX or the active page.
static struct {
    lwp_t thread;
    mutex_t lock;
    bool initialized, busy, done;
    char url[256], id[32];
    http_response_t result;
} job;
static u8 stack[32768] ATTRIBUTE_ALIGN(32);

static void *load(void *unused)
{
    (void)unused;
    http_get(job.url, &job.result);
    LWP_MutexLock(job.lock);
    job.done = true;
    LWP_MutexUnlock(job.lock);
    return NULL;
}

// The desktop sends a matte RGB preview. Key out the matte while tiling for GX.
static void upload(int slot, const u8 *rgb)
{
    u16 *dst = pixels[slot];
    for (int y = 0; y < H; y += 4)
        for (int x = 0; x < W; x += 4)
            for (int dy = 0; dy < 4; dy++)
                for (int dx = 0; dx < 4; dx++) {
                    const u8 *p = rgb + 3 * ((y + dy) * W + x + dx);
                    *dst++ = p[0] == 22 && p[1] == 35 && p[2] == 49
                                 ? 0
                                 : 0x8000 | ((p[0] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[2] >> 3);
                }
    texture(&cache[slot].tex, pixels[slot], W, H, GX_TF_RGB5A3);
    cache[slot].ready = true;
}

static void collect(void)
{
    if (!job.busy)
        return;
    LWP_MutexLock(job.lock);
    bool done = job.done;
    LWP_MutexUnlock(job.lock);
    if (!done)
        return;
    LWP_JoinThread(job.thread, NULL);
    job.busy = false;
    for (int i = 0; i < SLOTS; i++)
        if (!strcmp(cache[i].id, job.id)) {
            if (job.result.status == 200 && job.result.body_len == W * H * 3)
                upload(i, (const u8 *)job.result.body);
            else
                cache[i].retry = ticks + (job.result.status == 202 ? 24 : 1800);
        }
    http_response_free(&job.result);
}

GXTexObj *artwork(const char *server, const char *id)
{
    if (!server || !id[0])
        return NULL;
    if (!job.initialized) {
        if (LWP_MutexInit(&job.lock, false))
            return NULL;
        job.initialized = true;
    }
    collect();
    int slot = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (!strcmp(cache[i].id, id)) {
            slot = i;
            break;
        }
        if (cache[i].last < cache[slot].last)
            slot = i;
    }
    if (strcmp(cache[slot].id, id)) {
        snprintf(cache[slot].id, sizeof cache[slot].id, "%s", id);
        cache[slot].ready = false;
        cache[slot].retry = 0;
    }
    cache[slot].last = ticks + 1;
    if (cache[slot].ready)
        return &cache[slot].tex;
    if (!job.busy && ticks >= cache[slot].retry) {
        snprintf(job.url, sizeof job.url, strlen(id) == 6 ? "%s/api/v1/covers/%s.rgb"
                                                         : "%s/api/v1/online/%s/art", server, id);
        snprintf(job.id, sizeof job.id, "%s", id);
        job.done = false;
        job.busy = LWP_CreateThread(&job.thread, load, NULL, stack, sizeof stack, 65) == 0;
    }
    return NULL;
}
void artwork_reset(const char *id)
{
    for (int i = 0; i < SLOTS; i++)
        if (!strcmp(cache[i].id, id))
            cache[i].id[0] = 0;
}
void artwork_shutdown(void)
{
    if (job.busy) {
        LWP_JoinThread(job.thread, NULL);
        http_response_free(&job.result);
    }
    if (job.initialized)
        LWP_MutexDestroy(job.lock);
}
