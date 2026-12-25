/*
 * Wii Store channel: starts apps/wii-store/boot.dol from the SD card or USB drive.
 * Wii Store itself stays a Homebrew Channel app, so updating it never needs a new channel.
 */
#include <fat.h>
#include <gccore.h>
#include <ogc/usbstorage.h>
#include <sdcard/wiisd_io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#include <sys/stat.h>

#include "../../../wii/source/ios_handoff.h"

extern const u8 relocate_begin[], relocate_end[];

typedef struct {
    u32 offset[18], address[18], size[18];
    u32 bss, bss_size, entry;
} dol_header;

static bool in_mem1(u32 a, u32 n) { return a >= 0x80003400 && a < 0x81800000 && n <= 0x81800000 - a; }

/* Same checks as Wii Store's own loader: only standard libogc executables. */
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

static void *xfb;
static void show(const char *text)
{
    if (!xfb) {
        GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
        xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
        console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
        VIDEO_Configure(mode);
        VIDEO_SetNextFramebuffer(xfb);
        VIDEO_SetBlack(false);
        VIDEO_Flush();
        VIDEO_WaitVSync();
    }
    printf("\x1b[2J\x1b[6;4H%s\n", text);
}

static void back_to_menu(const char *why)
{
    show(why);
    printf("\n    Press any button to return to the Wii Menu.\n");
    WPAD_Init();
    PAD_Init();
    for (;;) {
        WPAD_ScanPads();
        PAD_ScanPads();
        if (WPAD_ButtonsDown(0) || PAD_ButtonsDown(0)) break;
        VIDEO_WaitVSync();
    }
    WPAD_Shutdown();
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

#ifdef FWD_DEBUG
#define STEP(...) do { char m[160]; snprintf(m, sizeof m, __VA_ARGS__); show(m); SYS_Report("fwd: %s\n", m); } while (0)
#else
#define STEP(...) do { } while (0)
#endif

/* Wait for any button, then go back to the Homebrew Channel. */
static void back_to_loader(void)
{
    printf("\n    Press any button to go back to the Homebrew Channel.\n");
    WPAD_Init();
    PAD_Init();
    for (;;) {
        WPAD_ScanPads();
        PAD_ScanPads();
        if (WPAD_ButtonsDown(0) || PAD_ButtonsDown(0)) break;
        VIDEO_WaitVSync();
    }
    WPAD_Shutdown();
    exit(0);
}

/* Started from the Homebrew Channel as apps/wiistore-channel/boot.dol: copy the WAD that sits
   next to it into <drive>:/wad/, the folder YAWM ModMii Edition opens by itself. */
static void installer(const char *self)
{
    const char *colon = strchr(self, ':');
    const char *slash = strrchr(self, '/');
    char dev[8], src[256], dst[64];
    if (!colon || !slash || colon - self > 4) {
        show("    Unknown location. Copy Wii-Store-Channel.wad to the wad folder by hand.");
        back_to_loader();
    }
    snprintf(dev, sizeof dev, "%.*s", (int)(colon - self), self);
    if (!strcmp(dev, "sd")) fatMountSimple("sd", &__io_wiisd);
    else
        for (int i = 0; i < 30; i++) {
            if (__io_usbstorage.startup() && __io_usbstorage.isInserted() && fatMountSimple("usb", &__io_usbstorage)) break;
            usleep(200000);
        }
    snprintf(src, sizeof src, "%.*s/Wii-Store-Channel.wad", (int)(slash - self), self);
    snprintf(dst, sizeof dst, "%s:/wad", dev);
    mkdir(dst, 0777);
    snprintf(dst, sizeof dst, "%s:/wad/Wii-Store-Channel.wad", dev);
    FILE *in = fopen(src, "rb"), *out = in ? fopen(dst, "wb") : NULL;
    bool ok = in && out;
    static char buf[32768];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) ok = false;
    if (in) fclose(in);
    if (out && fclose(out)) ok = false;
    char msg[512];
    if (ok)
        snprintf(msg, sizeof msg,
                 "    Wii-Store-Channel.wad is ready in %s:/wad/\n\n"
                 "    Now open YAWM ModMii Edition and choose the %s.\n"
                 "    The wad folder opens by itself: select Wii-Store-Channel.wad,\n"
                 "    press A, then A again to install the Wii Store channel.",
                 dev, strcmp(dev, "sd") ? "USB drive" : "SD card");
    else
        snprintf(msg, sizeof msg, "    Could not copy the WAD to %s:/wad/.\n    Is the drive full or locked?", dev);
    show(msg);
    back_to_loader();
}

int main(int argc, char **argv)
{
    /* Video first: waiting for a retrace without it never returns. */
    VIDEO_Init();
    if (argc > 0 && argv[0] && strstr(argv[0], "wiistore-channel")) installer(argv[0]);
    STEP("    start");
    static const char *paths[] = {"sd:/apps/wii-store/boot.dol", "usb:/apps/wii-store/boot.dol"};
    bool sd = fatMountSimple("sd", &__io_wiisd);
    STEP("    sd %d", sd);
    const char *path = sd && !access(paths[0], F_OK) ? paths[0] : NULL;
    bool usb = false;
    if (!path) {
        /* USB drives can take a few seconds to wake up. */
        for (int i = 0; i < 30 && !usb; i++) {
            usb = __io_usbstorage.startup() && __io_usbstorage.isInserted() && fatMountSimple("usb", &__io_usbstorage);
            if (!usb) usleep(200000);
        }
        if (usb && !access(paths[1], F_OK)) path = paths[1];
    }
    STEP("    path %s", path ? path : "none");
    if (!path) back_to_menu("    Wii Store is not on the SD card or USB drive.\n\n"
                            "    Copy the apps/wii-store folder from the Wii Store\n"
                            "    Homebrew ZIP to the root of your SD card or USB drive.");

    FILE *f = fopen(path, "rb");
    long len = 0;
    if (f) {
        fseek(f, 0, SEEK_END);
        len = ftell(f);
        rewind(f);
    }
    if (!f || len < 256 || len > 16 * 1024 * 1024) back_to_menu("    Wii Store's boot.dol could not be read.");
    u8 *top = SYS_GetArena2Hi();
    u8 *stub = (u8 *)(((uintptr_t)top - 2048) & ~(uintptr_t)31);
    u8 *image = (u8 *)(((uintptr_t)stub - len) & ~(uintptr_t)31);
    if (image < (u8 *)SYS_GetArena2Lo()) back_to_menu("    Not enough memory to start Wii Store.");
    SYS_SetArena2Hi(image);
    size_t got = fread(image, 1, len, f);
    fclose(f);
    u8 *slot = got == (size_t)len ? argument_slot((dol_header *)image, len) : NULL;
    if (!slot) back_to_menu("    Wii Store's boot.dol is damaged.\n    Copy it again from the Wii Store Homebrew ZIP.");

    /* argv[0] = where Wii Store lives, so it finds its files and updates itself there. */
    char *args = (char *)stub + 512;
    int size = snprintf(args, 200, "%s", path) + 1;
    /* argv[1] names this forwarder build, so Wii Store can show which channel started it. */
    size += snprintf(args + size, 32, "channel=4") + 1;
    args[size++] = 0;
    struct __argv hdr = {.argvMagic = ARGV_MAGIC, .commandLine = args, .length = size};
    memcpy(slot, &hdr, sizeof hdr);
    memcpy(stub, relocate_begin, relocate_end - relocate_begin);
    DCFlushRange(image, top - image);
    ICInvalidateRange(stub, 512);

    STEP("    jumping, %ld bytes", len);
    if (sd) fatUnmount("sd:");
    if (usb) fatUnmount("usb:");
    __io_wiisd.shutdown();
    __io_usbstorage.shutdown();
    /* Hand over a fresh IOS, as the Homebrew Channel and Wii Store's own loader do:
       otherwise the USB port stays held and Wii Store cannot mount the drive again. */
    USB_Deinitialize();
    ios_handoff();
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    IRQ_Disable();
    ((void (*)(void *))stub)(image);
    __builtin_unreachable();
}
