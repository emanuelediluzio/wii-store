/*
 * Shows the "next wake-up allowed" field of /shared2/wc24/misc.bin and, on a
 * button press, sets it back to zero (the value of a console that never got a
 * wake mail). Only those 8 bytes change, and only after the whole file has
 * been copied to the SD card or USB drive.
 * Field: offset 0x38, see https://wiibrew.org/wiki/WiiConnect24
 */
#include <fat.h>
#include <gccore.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#include "../../wii-sync/source/perms.h"

#define MISC      "/shared2/wc24/misc.bin"
#define MISC_SIZE 0x400
#define GATE      0x38

static u8 buf[MISC_SIZE] ATTRIBUTE_ALIGN(32);

/* Test build: everything printed also goes to a NAND file, so that an
 * unattended run in Dolphin can be read afterwards. */
#ifdef AUTO_APPLY
static char report[2048] ATTRIBUTE_ALIGN(32);
static int report_len;
#define say(...) do { printf(__VA_ARGS__); \
    report_len += snprintf(report + report_len, sizeof(report) - report_len, __VA_ARGS__); } while (0)
static void report_save(void)
{
    static const char *path = "/shared2/wrp-test.log";
    ISFS_Delete(path);
    ISFS_CreateFile(path, 0, 3, 3, 3);
    s32 fd = ISFS_Open(path, ISFS_OPEN_RW);
    if (fd < 0) return;
    ISFS_Write(fd, report, sizeof(report));
    ISFS_Close(fd);
}
#else
#define say(...) printf(__VA_ARGS__)
#endif

static int nand_read(u8 *out)
{
    s32 fd = ISFS_Open(MISC, ISFS_OPEN_READ);
    if (fd < 0) return fd;
    s32 n = ISFS_Read(fd, buf, MISC_SIZE);
    ISFS_Close(fd);
    if (n != MISC_SIZE) return -1;
    memcpy(out, buf, MISC_SIZE);
    return 0;
}

static int nand_write(const u8 *data)
{
    u8 check[MISC_SIZE];
    memcpy(buf, data, MISC_SIZE);
    s32 fd = ISFS_Open(MISC, ISFS_OPEN_RW);
    if (fd < 0) return fd;
    s32 n = ISFS_Write(fd, buf, MISC_SIZE);
    s32 c = ISFS_Close(fd);
    if (n != MISC_SIZE || c < 0) return -1;
    return nand_read(check) || memcmp(check, data, MISC_SIZE) ? -1 : 0;
}

/* A new numbered copy each time, read back before anything is written. */
static int save_copy(const u8 *data)
{
    static const char *roots[] = {"usb:", "sd:"};
    static const char *parts[] = {"/apps", "/apps/wii-remote-play", "/apps/wii-remote-play/backups"};
    for (int r = 0; r < 2; r++) {
        char path[128];
        struct stat st;
        snprintf(path, sizeof(path), "%s/", roots[r]);
        if (stat(path, &st)) continue;              /* not mounted */
        for (int p = 0; p < 3; p++) {
            snprintf(path, sizeof(path), "%s%s", roots[r], parts[p]);
            mkdir(path, 0777);
        }
        for (int n = 0; n < 100; n++) {
            snprintf(path, sizeof(path), "%s%s/misc.bin.%02d", roots[r], parts[2], n);
            if (stat(path, &st) == 0) continue;
            FILE *f = fopen(path, "wb");
            if (!f) break;
            size_t w = fwrite(data, 1, MISC_SIZE, f);
            if (fclose(f) || w != MISC_SIZE) break;
            u8 check[MISC_SIZE];
            f = fopen(path, "rb");
            if (!f) break;
            size_t got = fread(check, 1, MISC_SIZE, f);
            fclose(f);
            if (got != MISC_SIZE || memcmp(check, data, MISC_SIZE)) break;
            say("Copy saved: %s\n", path);
            return 0;
        }
    }
    return -1;
}

static void show(const u8 *d)
{
    say("Wake timer field:");
    for (int i = 0; i < 8; i++) say(" %02x", d[GATE + i]);
    say("\n");
}

static void clear_gate(const u8 *old)
{
    u8 next[MISC_SIZE];
    memcpy(next, old, MISC_SIZE);
    memset(next + GATE, 0, 8);
    if (save_copy(old)) { say("Cannot save a copy. Nothing changed.\n"); return; }
    if (nand_write(next)) {
        say("Writing FAILED. Old file: %s\n", nand_write(old) ? "NOT restored" : "restored");
        return;
    }
    say("DONE. Wake timer cleared and read back.\n");
}

int main(void)
{
    VIDEO_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(fb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    WPAD_Init();

    say("\n\nwii-wakegate - WiiConnect24 24 h wake timer\n\n");
    int patched = perms_unlock_nand();
    int isfs = ISFS_Initialize();
    int fat = fatInitDefault();
    say("IOS%d patched=%d isfs=%d storage=%d\n", (int)IOS_GetVersion(), patched, isfs, fat);

    u8 data[MISC_SIZE];
    int r = isfs < 0 ? isfs : nand_read(data);
    if (r) {
        say("Cannot read %s (error %d).\n", MISC, r);
    } else {
        show(data);
        say("Console clock (Unix time): %08x\n\n", (unsigned)time(NULL));
        static const u8 zero[8];
        if (!memcmp(data + GATE, zero, 8)) {
            say("The timer is already zero: nothing to clear.\n");
        } else if (!fat) {
            say("No USB or SD for the copy: nothing will be written.\n");
        } else {
            say("A = clear the timer\nB or HOME = leave\n\n");
#ifdef AUTO_APPLY /* test build only */
            clear_gate(data);
            report_save();
#else
            for (;;) {
                WPAD_ScanPads();
                u32 b = WPAD_ButtonsDown(0);
                if (b & WPAD_BUTTON_A) { clear_gate(data); break; }
                if (b & (WPAD_BUTTON_B | WPAD_BUTTON_HOME)) { say("Nothing changed.\n"); break; }
                VIDEO_WaitVSync();
            }
#endif
        }
    }

    say("\nClosing in 30 s.\n");
#ifdef AUTO_APPLY
    report_save();
#endif
    sleep(30);
    fatUnmount("sd:");
    fatUnmount("usb:");
    ISFS_Deinitialize();
    return 0;
}
