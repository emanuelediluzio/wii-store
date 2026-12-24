/*
 * Adds one entry to the WiiConnect24 download list: the Wii then asks the
 * home server for a message every few minutes, in standby too. Also removes
 * it. Nothing is written without a button press and a copy on SD/USB.
 * Send it with: python3 tools/wiiload.py <wii-ip> waketask.dol
 */
#include <fat.h>
#include <gccore.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#include "task.h"
#include "../../wii-sync/source/perms.h"

#ifndef TASK_URL
#define TASK_URL "http://192.168.1.15:8080/bootmail"
#endif
#define MINUTES 2

static const char *nand = "/shared2/wc24/nwc24dl.bin";
static u8 now[DL_SIZE] ATTRIBUTE_ALIGN(32), next[DL_SIZE] ATTRIBUTE_ALIGN(32), check[DL_SIZE] ATTRIBUTE_ALIGN(32);

static int nand_read(u8 *out)
{
    s32 fd = ISFS_Open(nand, ISFS_OPEN_READ);
    if (fd < 0) return fd;
    s32 n = ISFS_Read(fd, out, DL_SIZE);
    ISFS_Close(fd);
    return n == DL_SIZE ? 0 : -1;
}

/* Overwrites the existing file (owner and permissions stay) and reads it back. */
static int nand_write(u8 *data)
{
    s32 fd = ISFS_Open(nand, ISFS_OPEN_RW);
    if (fd < 0) return fd;
    s32 n = ISFS_Write(fd, data, DL_SIZE);
    s32 c = ISFS_Close(fd);
    if (n != DL_SIZE || c < 0) return -1;
    return nand_read(check) || memcmp(check, data, DL_SIZE) ? -1 : 0;
}

/* A new numbered copy of the current file every time. */
static int save_copy(char *path, size_t size)
{
    static const char *roots[] = {"usb:", "sd:"};
    static const char *parts[] = {"/apps", "/apps/wii-remote-play", "/apps/wii-remote-play/backups"};
    struct stat st;
    for (int i = 0; i < 2; i++) {
        snprintf(path, size, "%s/", roots[i]);
        if (stat(path, &st)) continue;
        for (int p = 0; p < 3; p++) {
            snprintf(path, size, "%s%s", roots[i], parts[p]);
            mkdir(path, 0777);
        }
        for (int n = 1; n < 100; n++) {
            snprintf(path, size, "%s%s/nwc24dl-%02d.bin", roots[i], parts[2], n);
            if (stat(path, &st) == 0) continue;
            FILE *f = fopen(path, "wb");
            if (!f) break;
            size_t w = fwrite(now, 1, DL_SIZE, f);
            if (fclose(f) || w != DL_SIZE || !(f = fopen(path, "rb"))) break;
            w = fread(check, 1, DL_SIZE, f);
            fclose(f);
            if (w == DL_SIZE && !memcmp(check, now, DL_SIZE)) return 0;
            break;
        }
    }
    return -1;
}

static void change(int add)
{
    char path[128];
    memcpy(next, now, DL_SIZE);
    int slot = add ? task_add(next, TASK_URL, MINUTES) : task_remove(next, TASK_URL);
    if (slot < 0) { printf("%s Nothing changed.\n", add ? "No free slot." : "Our entry is not there."); return; }
    if (save_copy(path, sizeof(path))) { printf("Cannot save a copy. Nothing changed.\n"); return; }
    printf("Copy saved: %s\n", path);
    if (nand_write(next)) {
        printf("Writing FAILED. Old list %s\n", nand_write(now) ? "NOT restored" : "restored");
        return;
    }
    printf("DONE. Entry %d %s and read back.\n", slot, add ? "written" : "removed");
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

    printf("\n\nwii-waketask - WiiConnect24 download list\n\n");
    int patched = perms_unlock_nand();
    int isfs = ISFS_Initialize();
    fatInitDefault();
    int r = isfs < 0 ? isfs : nand_read(now);
    printf("IOS%d patched=%d isfs=%d list=%d\n", (int)IOS_GetVersion(), patched, isfs, r);

    if (r || !dl_valid(now)) {
        printf("Cannot use the download list. Nothing will be written.\n");
    } else {
        int slot = task_find(now, TASK_URL);
        printf("Address: %s\n", TASK_URL);
        if (slot < 0) {
            printf("Our entry: not installed\n");
        } else {
            u8 *e = DL_ENTRY(now, slot);
            printf("Our entry: %d  error=%d (%d)  left=%d  last=%u  next=%u\n", slot,
                   (int)dl_be32(e + 0x20), e[0x1A] << 8 | e[0x1B], e[0x18] << 8 | e[0x19],
                   dl_be32(e + 0x30), dl_be32(DL_RECORD(now, slot) + 4));
        }
        printf("\nA = add our entry\n1 = remove our entry\nB or HOME = leave\n\n");
#ifdef AUTO_APPLY /* test build only: no button needed */
        change(1);
#else
        for (;;) {
            WPAD_ScanPads();
            u32 b = WPAD_ButtonsDown(0);
            if (b & WPAD_BUTTON_A) { change(1); break; }
            if (b & WPAD_BUTTON_1) { change(0); break; }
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
