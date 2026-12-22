#include <gccore.h>
#include <ogc/ipc.h>
#include <stdio.h>
#include <string.h>
#include "disc.h"

/* Raw /dev/di ioctls, as used by every disc loader. Buffers must be 32-byte aligned. */
#define DI_READ_ID 0x70
#define DI_RESET 0x8A
#define DI_COVER 0x88
#define WII_MAGIC 0x5D1C9EA3
#define GC_MAGIC 0xC2339F3D

static u32 in[8] ATTRIBUTE_ALIGN(32);
static u32 outbuf[8] ATTRIBUTE_ALIGN(32);

static int di_call(int fd, u32 cmd, u32 arg)
{
    memset(in, 0, sizeof in);
    memset(outbuf, 0, sizeof outbuf);
    in[0] = cmd << 24;
    in[1] = arg;
    return IOS_Ioctl(fd, cmd, in, sizeof in, outbuf, sizeof outbuf);
}

bool disc_probe(ws_installed_t *out)
{
    int fd = IOS_Open("/dev/di", 0);
    if (fd < 0)
        return false;
    bool ok = false;
    /* Cover bit 1 set means a disc is present in the slot. */
    if (di_call(fd, DI_COVER, 0) == 1 && (outbuf[0] & 2) && di_call(fd, DI_RESET, 1) == 1 &&
        di_call(fd, DI_READ_ID, 0) == 1) {
        const u8 *h = (const u8 *)outbuf;
        u32 wii = outbuf[6], gc = outbuf[7];
        if (wii == WII_MAGIC || gc == GC_MAGIC) {
            memset(out, 0, sizeof *out);
            for (int i = 0; i < 6; i++)
                out->id[i] = (h[i] >= '0' && h[i] <= 'Z') ? h[i] : '0';
            strcpy(out->platform, wii == WII_MAGIC ? "discwii" : "discgc");
            snprintf(out->name, sizeof out->name, "%s disc  [%s]",
                     wii == WII_MAGIC ? "Wii" : "GameCube", out->id);
            strcpy(out->path, "di");
            ok = true;
        }
    }
    IOS_Close(fd);
    return ok;
}
