/*
 * Installed as Priiloader's autoboot file. After a remote wake (KD has left a
 * boot order for our channel in NANDBOOTINFO) it starts the sync channel; at
 * any other power-on, or if anything looks wrong, it starts the Wii Menu.
 * To undo: hold RESET at power-on, Priiloader settings, Autoboot: System Menu.
 */
#include <gccore.h>
#include <ogc/wiilaunch.h>
#include <stdio.h>
#include <string.h>
#include "pick.h"
#include "../../wii-sync/source/perms.h"

#define NBI  "/shared2/sys/NANDBOOTINFO"
#define MISC "/shared2/wc24/misc.bin"
#define MISC_SIZE 0x400
#define GATE 0x38 /* "next wake-up allowed", see wii-wakegate */

static u8 nbi[NBI_SIZE] ATTRIBUTE_ALIGN(32), misc[MISC_SIZE] ATTRIBUTE_ALIGN(32), check[NBI_SIZE] ATTRIBUTE_ALIGN(32);

static int nand_read(const char *path, u8 *out, u32 size)
{
    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd < 0) return fd;
    s32 n = ISFS_Read(fd, out, size);
    ISFS_Close(fd);
    return n == (s32)size ? 0 : -1;
}

static int nand_write(const char *path, const u8 *data, u32 size)
{
    s32 fd = ISFS_Open(path, ISFS_OPEN_RW);
    if (fd < 0) return fd;
    s32 n = ISFS_Write(fd, data, size);
    s32 c = ISFS_Close(fd);
    if (n != (s32)size || c < 0) return -1;
    return nand_read(path, check, size) || memcmp(check, data, size) ? -1 : 0;
}

static void report(const char *what, int a, int b, int c)
{
#ifdef TEST_REPORT
    static const char *path = "/shared2/wrp-test.log";
    static char text[128] ATTRIBUTE_ALIGN(32);
    memset(text, 0, sizeof(text));
    snprintf(text, sizeof(text), "%s %d %d %d\n", what, a, b, c);
    ISFS_Delete(path);
    ISFS_CreateFile(path, 0, 3, 3, 3);
    s32 fd = ISFS_Open(path, ISFS_OPEN_RW);
    if (fd >= 0) { ISFS_Write(fd, text, sizeof(text)); ISFS_Close(fd); }
#endif
}

/* The Wii Menu normally resets this after a wake; we skip the menu. Left
 * alone, the next remote wake would be refused for 24 hours. */
static int clear_gate(void)
{
    static const u8 zero[8];
    if (nand_read(MISC, misc, MISC_SIZE)) return -1;
    if (!memcmp(misc + GATE, zero, 8)) return 0;
    memset(misc + GATE, 0, 8);
    return nand_write(MISC, misc, MISC_SIZE) ? -1 : 1;
}

static void start_menu(void)
{
    /* Priiloader runs again before the menu: "Pune" makes it skip autoboot,
     * and so does the "return to menu" state set by WII_ReturnToMenu. */
    static const u32 where[] = {0x8132FFFB, 0x817FEFF0};
    static const u8 word[] = {'P', 'u', 'n', 'e'};
    for (int i = 0; i < 2; i++) {
        for (int b = 0; b < 4; b++) ((vu8 *)where[i])[b] = word[b];
        DCFlushRange((void *)(where[i] & ~31), 64);
    }
    WII_ReturnToMenu();
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

int main(void)
{
    VIDEO_Init();
    VIDEO_SetBlack(TRUE);
    VIDEO_Flush();

    int patched = perms_unlock_nand();
    int isfs = ISFS_Initialize();
    int remote = isfs >= 0 && !nand_read(NBI, nbi, NBI_SIZE) && pick_is_remote(nbi);
    int used = -1, gate = -1;
    if (remote) {
        /* Use the order up first: if that fails, a normal start is safer than
         * starting the sync at every power-on. */
        memset(nbi, 0, NBI_SIZE);
        used = nand_write(NBI, nbi, NBI_SIZE);
        gate = clear_gate();
    }
    report(remote ? "remote" : "normal", used, gate, patched);
    ISFS_Deinitialize();

    WII_Initialize();
    if (remote && !used) WII_LaunchTitle(0x0001000857525053ULL); /* returns only on error */
    start_menu();
    return 0;
}
