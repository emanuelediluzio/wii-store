#include <network.h>
#include "music.h"
#include "covers.h"
#include <gccore.h>
#include <ogc/ipc.h>
#include <wiiuse/wpad.h>
#include <ogc/machine/processor.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <strings.h>
#include "artwork.h"
#include "play.h"
#include "pads.h"
#include "ios_handoff.h"
#include "meta_args.h"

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

static bool in_dolphin(void)
{
    int fd = IOS_Open("/dev/dolphin", 0);
    if (fd < 0) return false;
    IOS_Close(fd);
    return true;
}

/* Stages a DOL in MEM2 and jumps to it. args = argv[0] path followed by tail bytes. */
static const char *boot_dol(const char *path, const void *tail, int tail_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return "Missing boot.dol.";
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    if (len < 256 || len > 16 * 1024 * 1024) {
        fclose(f);
        return "Invalid DOL size.";
    }
    /* Reserve the staging buffer from the unused MEM2 arena: 512 B stub + 1.5 KiB args. */
    u8 *top = SYS_GetArena2Hi();
    u8 *stub = (u8 *)(((uintptr_t)top - 2048) & ~(uintptr_t)31);
    u8 *image = (u8 *)(((uintptr_t)stub - len) & ~(uintptr_t)31);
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
    char *args = (char *)stub + 512;
    int size = snprintf(args, 256, "%s", path) + 1;
    if (tail_len > 1536 - size - 1) {
        SYS_SetArena2Hi(top);
        return "Launch arguments too long.";
    }
    memcpy(args + size, tail, tail_len);
    size += tail_len;
    args[size++] = 0;
    struct __argv argv = {.argvMagic = ARGV_MAGIC, .commandLine = args, .length = size};
    _Static_assert(sizeof(argv) <= 24, "argument header too large");
    memcpy(slot, &argv, sizeof argv);
    memcpy(stub, relocate_begin, relocate_end - relocate_begin);
    DCFlushRange(image, top - image);
    ICInvalidateRange(stub, 512);
    music_stop();
    artwork_shutdown();
    covers_close();
    storage_shutdown();
    net_deinit();
    WPAD_Shutdown();
    /* Start the next loader on a fresh IOS, as the Homebrew Channel does: otherwise
       USB Loader GX finds the USB port still held and waits for it in vain. */
    USB_Deinitialize();
    ios_handoff();
    GX_DrawDone();
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    IRQ_Disable();
    ((void (*)(void *))stub)(image);
    __builtin_unreachable();
}

/* The arguments in the meta.xml next to a boot.dol, as the Homebrew Channel passes them. */
static int app_args(const char *dol, char *out, int room)
{
    char path[320];
    const char *slash = strrchr(dol, '/');
    if (!slash || snprintf(path, sizeof path, "%.*s/meta.xml", (int)(slash - dol), dol) >= (int)sizeof path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    static char xml[16384];
    xml[fread(xml, 1, sizeof xml - 1, f)] = 0;
    fclose(f);
    return meta_args(xml, out, room);
}

/* Nintendont's NIN_CFG v11 (common/include/CommonConfig.h), passed as argv[1]. */
typedef struct {
    u32 magic, version, config, video_mode, language;
    char game_path[255], cheat_path[255];
    u32 max_pads, game_id;
    u8 memcard_blocks;
    s8 video_scale, video_offset;
    u8 network_profile;
    u32 wiiu_gamepad_slot;
} nin_cfg;

static const char *boot_nintendont(const char *game_path, const char *id, bool usb,
                                   const ws_storage_t *dev)
{
    if (in_dolphin())
        return "Nintendont requires a console here.\nOpen the disc image in Dolphin.";
    char path[64];
    snprintf(path, sizeof path, "%sapps/nintendont/boot.dol", dev->root);
    if (access(path, F_OK) != 0)
        strcpy(path, "sd:/apps/nintendont/boot.dol");
    if (access(path, F_OK) != 0 && access("usb:/apps/nintendont/boot.dol", F_OK) == 0)
        strcpy(path, "usb:/apps/nintendont/boot.dol");
    if (access(path, F_OK) != 0)
        return "Install Nintendont in sd:/apps/nintendont/";
    static nin_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.magic = 0x01070CF6;
    cfg.version = 0x0B;
    /* Auto boot, memory card emulation, USB when the game sits on USB. */
    cfg.config = (1u << 7) | (1u << 3) | (usb ? 1u << 10 : 0);
    cfg.video_mode = 0;          /* NIN_VID_AUTO */
    cfg.language = 0xFFFFFFFFu;  /* NIN_LAN_AUTO */
    cfg.max_pads = 4;
    cfg.memcard_blocks = 2;      /* 251 blocks */
    snprintf(cfg.game_path, sizeof cfg.game_path, "%s", game_path);
    memcpy(&cfg.game_id, id, 4);
    return boot_dol(path, &cfg, sizeof cfg);
}

const char *play_restart(const char *path) { return boot_dol(path, NULL, 0); }

const char *play_disc(const ws_installed_t *disc, const ws_storage_t *dev)
{
    if (!strcmp(disc->platform, "discgc"))
        return boot_nintendont("di", disc->id, false, dev);
    /* Wii discs boot through the System Menu disc channel. */
    music_stop();
    artwork_shutdown();
    covers_close();
    storage_shutdown();
    net_deinit();
    WPAD_Shutdown();
    /* Start the next loader on a fresh IOS, as the Homebrew Channel does: otherwise
       USB Loader GX finds the USB port still held and waits for it in vain. */
    USB_Deinitialize();
    ios_handoff();
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
    return "Could not return to the Wii Menu.";
}

const char *play_installed(const ws_installed_t *game, const ws_storage_t *dev)
{
    if (!strcmp(game->platform, "app")) {
        char path[288];
        snprintf(path, sizeof path, "%s/boot.dol", game->path);
        if (!strcasecmp(game->name, "usbloader_gx") && in_dolphin())
            return "USB Loader GX requires a console here.\nOpen the disc image in Dolphin.";
        char tail[1024];
        return boot_dol(path, tail, app_args(path, tail, sizeof tail));
    }
    for (int i = 0; i < 6; ++i)
        if (!isalnum((unsigned char)game->id[i])) return "Invalid game ID.";
    if (!strcmp(game->platform, "gamecube")) {
        const char *rel = strchr(game->path, ':');
        char iso[256];
        snprintf(iso, sizeof iso, "%s/game.iso", rel ? rel + 1 : game->path);
        return boot_nintendont(iso, game->id, dev->id == DEV_USB, dev);
    }
    if (!storage_game_installed(dev, game->id)) return "Game file missing. Reinstall first.";
    if (in_dolphin())
        return "USB Loader GX requires a console here.\nOpen the disc image in Dolphin.";
    char path[64], tail[1024];
    strcpy(path, "sd:/apps/usbloader_gx/boot.dol");
    if (access(path, F_OK) != 0 && dev->id == DEV_USB)
        strcpy(path, "usb:/apps/usbloader_gx/boot.dol");
    if (access(path, F_OK) != 0) return "Install USB Loader GX in sd:/apps/usbloader_gx/";
    /* First GX's own arguments (which IOS and USB port to use), then ours, which win. */
    int n = app_args(path, tail, sizeof tail - 32);
    n += sprintf(tail + n, "-sdmode=%d", dev->id == DEV_SD) + 1;
    n += sprintf(tail + n, "%s", game->id) + 1;
    pads_before_launch(dev, game->id);
    return boot_dol(path, tail, n);
}
