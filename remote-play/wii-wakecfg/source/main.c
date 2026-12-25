/*
 * Points the Wii's WiiConnect24 mail at the home wake server, or puts the
 * original settings back. Nothing is written without a button press, and
 * never without a copy of the original on the SD card or USB drive.
 * Send it with: python3 tools/wiiload.py <wii-ip> wakecfg.dol
 */
#include <fat.h>
#include <gccore.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#include "cfg.h"
#include "../../wii-sync/source/perms.h"

#ifndef WAKE_SERVER
#define WAKE_SERVER "http://192.168.1.15:8080"
#endif

static const char *nand[2] = {"/shared2/wc24/nwc24msg.cfg", "/shared2/wc24/nwc24msg.cbk"};
static const char *copy[2] = {"nwc24msg.cfg.orig", "nwc24msg.cbk.orig"};
static unsigned char current[2][CFG_SIZE] ATTRIBUTE_ALIGN(32);

static int nand_read(const char *path, unsigned char *out)
{
    static u8 buf[CFG_SIZE] ATTRIBUTE_ALIGN(32);
    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd < 0) return fd;
    s32 n = ISFS_Read(fd, buf, CFG_SIZE);
    ISFS_Close(fd);
    if (n != CFG_SIZE) return -1;
    memcpy(out, buf, CFG_SIZE);
    return 0;
}

/* Overwrites the existing file (owner and permissions stay) and reads it back. */
static int nand_write(const char *path, const unsigned char *data)
{
    static u8 buf[CFG_SIZE] ATTRIBUTE_ALIGN(32);
    unsigned char check[CFG_SIZE];
    memcpy(buf, data, CFG_SIZE);
    s32 fd = ISFS_Open(path, ISFS_OPEN_RW);
    if (fd < 0) return fd;
    s32 n = ISFS_Write(fd, buf, CFG_SIZE);
    s32 c = ISFS_Close(fd);
    if (n != CFG_SIZE || c < 0) return -1;
    if (nand_read(path, check) || memcmp(check, data, CFG_SIZE)) return -1;
    return 0;
}

static int file_read(const char *path, unsigned char *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(out, 1, CFG_SIZE, f);
    fclose(f);
    return n == CFG_SIZE && cfg_valid(out) ? 0 : -1;
}

/* Makes sure a copy of the original exists; an older copy is never replaced. */
static int keep_original(const char *dir, int i)
{
    char path[128];
    unsigned char check[CFG_SIZE];
    snprintf(path, sizeof(path), "%s/%s", dir, copy[i]);
    struct stat st;
    if (stat(path, &st) == 0) return file_read(path, check);
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(current[i], 1, CFG_SIZE, f);
    if (fclose(f) || n != CFG_SIZE) return -1;
    return file_read(path, check) || memcmp(check, current[i], CFG_SIZE) ? -1 : 0;
}

static int backup_dir(char *dir, size_t size)
{
    static const char *roots[] = {"usb:", "sd:"};
    for (int i = 0; i < 2; i++) {
        static const char *parts[] = {"/apps", "/apps/wii-remote-play", "/apps/wii-remote-play/backups"};
        struct stat st;
        snprintf(dir, size, "%s/", roots[i]);
        if (stat(dir, &st)) continue;
        for (int p = 0; p < 3; p++) {
            snprintf(dir, size, "%s%s", roots[i], parts[p]);
            mkdir(dir, 0777);
        }
        if (stat(dir, &st) == 0) return 0;
    }
    return -1;
}

static void apply(const char *dir)
{
    unsigned char next[2][CFG_SIZE];
    for (int i = 0; i < 2; i++) {
        memcpy(next[i], current[i], CFG_SIZE);
        if (keep_original(dir, i)) { printf("Cannot save the original copy. Nothing changed.\n"); return; }
        if (cfg_apply(next[i], WAKE_SERVER)) { printf("Unexpected file. Nothing changed.\n"); return; }
    }
    for (int i = 0; i < 2; i++) {
        if (nand_write(nand[i], next[i])) {
            printf("Writing %s FAILED. Putting the old files back...\n", nand[i]);
            for (int j = 0; j <= i; j++)
                printf("  %s: %s\n", nand[j], nand_write(nand[j], current[j]) ? "FAILED" : "restored");
            return;
        }
    }
    printf("DONE. Wake settings written and read back.\n");
}

static void restore(const char *dir)
{
    unsigned char old[2][CFG_SIZE];
    for (int i = 0; i < 2; i++) {
        char path[128];
        snprintf(path, sizeof(path), "%s/%s", dir, copy[i]);
        if (file_read(path, old[i])) { printf("No good copy at %s. Nothing changed.\n", path); return; }
    }
    for (int i = 0; i < 2; i++)
        printf("%s: %s\n", nand[i], nand_write(nand[i], old[i]) ? "FAILED" : "original restored");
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

    printf("\n\nwii-wakecfg - WiiConnect24 wake settings\n\n");
    char dir[64] = "";
    int patched = perms_unlock_nand();
    int isfs = ISFS_Initialize();
    int mounted = fatInitDefault() && !backup_dir(dir, sizeof(dir));
    printf("IOS%d patched=%d isfs=%d backups=%s\n", (int)IOS_GetVersion(), patched, isfs,
           mounted ? dir : "none");

    int ready = isfs >= 0 && mounted;
    for (int i = 0; ready && i < 2; i++) {
        int r = nand_read(nand[i], current[i]);
        if (r || !cfg_valid(current[i])) {
            printf("Cannot use %s (error %d). Nothing will be written.\n", nand[i], r);
            ready = 0;
        }
    }

    if (ready) {
        printf("\nWake server: %s\n", WAKE_SERVER);
        printf("Current wakeup flag: %d\n\n", current[0][0x3FB]);
        printf("A = write the wake settings\n1 = put the original settings back\nB or HOME = leave\n\n");
#ifdef AUTO_APPLY /* test build only: no button needed */
        apply(dir);
#else
        for (;;) {
            WPAD_ScanPads();
            u32 b = WPAD_ButtonsDown(0);
            if (b & WPAD_BUTTON_A) { apply(dir); break; }
            if (b & WPAD_BUTTON_1) { restore(dir); break; }
            if (b & (WPAD_BUTTON_B | WPAD_BUTTON_HOME)) { printf("Nothing changed.\n"); break; }
            VIDEO_WaitVSync();
        }
#endif
    }

    printf("\nClosing in 30 s.\n");
    sleep(30);
    fatUnmount("sd:");
    fatUnmount("usb:");
    ISFS_Deinitialize();
    return 0;
}
