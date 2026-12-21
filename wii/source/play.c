#include "music.h"
#include <gccore.h>
#include <ogc/ipc.h>
#include <wiiuse/wpad.h>
#include <ogc/machine/processor.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "artwork.h"
#include "play.h"

extern const u8 relocate_begin[], relocate_end[];

typedef struct {
    u32 offset[18], address[18], size[18];
    u32 bss, bss_size, entry;
} dol_header;

static bool in_mem1(u32 address, u32 size)
{
    return address >= 0x80003400 && address < 0x81800000 && size <= 0x81800000 - address;
}

/* Only accept standard libogc executables with an argument slot at entry+8. */
static u8 *argument_slot(dol_header *h, u32 length)
{
    if ((h->entry & 3) || (h->bss_size && !in_mem1(h->bss, h->bss_size))) return NULL;
    u8 *slot = NULL;
    for (int i = 0; i < 18; ++i) {
        u32 n = h->size[i], a = h->address[i], o = h->offset[i];
        if (!n) continue;
        if (!in_mem1(a, n) || o < 256 || o > length || n > length - o) return NULL;
        if (i < 7 && n >= 32 && h->entry >= a && h->entry - a <= n - 32) {
            u8 *p = (u8 *)h + o + (h->entry - a);
            if (!memcmp(p + 4, "_arg", 4)) slot = p + 8;
        }
    }
    return slot;
}

const char *play_installed(const ws_installed_t *game, const ws_storage_t *dev)
{
    bool app = !strcmp(game->platform, "app");
    char path[288];
    if (app) {
        snprintf(path, sizeof path, "%s/boot.dol", game->path);
    } else {
        for (int i = 0; i < 6; ++i)
            if (!isalnum((unsigned char)game->id[i])) return "Invalid game ID.";
        if (!storage_game_installed(dev, game->id)) return "Game file missing. Reinstall first.";
        strcpy(path, "sd:/apps/usbloader_gx/boot.dol");
    }
    /* GX r1283 fails during initialization under Dolphin, even standalone. */
    if (!app || !strcasecmp(game->name, "usbloader_gx")) {
        int fd = IOS_Open("/dev/dolphin", 0);
        if (fd >= 0) {
            IOS_Close(fd);
            return "USB Loader GX requires a console here.\nOpen the disc image in Dolphin.";
        }
    }
    FILE *f = fopen(path, "rb");
    if (!app && !f && dev->id == DEV_USB) {
        strcpy(path, "usb:/apps/usbloader_gx/boot.dol");
        f = fopen(path, "rb");
    }
    if (!f) return app ? "Missing boot.dol." : "Install USB Loader GX in sd:/apps/usbloader_gx/";
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    if (len < 256 || len > 16 * 1024 * 1024) {
        fclose(f);
        return "Invalid DOL size.";
    }
    /* Reserve the staging buffer from the unused MEM2 arena. */
    u8 *top = SYS_GetArena2Hi();
    u8 *image = (u8 *)(((uintptr_t)top - len - 1024) & ~(uintptr_t)31);
    if (image < (u8 *)SYS_GetArena2Lo()) {
        fclose(f);
        return "Not enough free memory to launch.";
    }
    SYS_SetArena2Hi(image);
    size_t read = fread(image, 1, len, f);
    fclose(f);
    u8 *slot = read == (size_t)len ? argument_slot((dol_header *)image, len) : NULL;
    if (!slot) {
        SYS_SetArena2Hi(top);
        return "Incomplete or unsupported DOL.";
    }
    u8 *stub = top - 1024;
    char *args = (char *)stub + 512;
    int size = sprintf(args, "%s", path) + 1;
    if (!app) {
        size += sprintf(args + size, "-sdmode=%d", dev->id == DEV_SD) + 1;
        size += sprintf(args + size, "%s", game->id) + 1;
    }
    args[size++] = 0;
    struct __argv argv = {.argvMagic = ARGV_MAGIC, .commandLine = args, .length = size};
    _Static_assert(sizeof(argv) <= 24, "argument header too large");
    memcpy(slot, &argv, sizeof argv);
    memcpy(stub, relocate_begin, relocate_end - relocate_begin);
    DCFlushRange(image, top - image);
    ICInvalidateRange(stub, 512);
    music_stop();
    artwork_shutdown();
    storage_shutdown();
    WPAD_Shutdown();
    GX_DrawDone();
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    IRQ_Disable();
    ((void (*)(void *))stub)(image);
    __builtin_unreachable();
}
