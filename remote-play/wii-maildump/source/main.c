/*
 * Diagnostic: reads the WiiConnect24 mail files and sends copies to
 * tools/dump_receiver.py on the home computer. Never writes to the NAND.
 */
#include <errno.h>
#include <gccore.h>
#include <network.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../../wii-sync/source/http.h"
#include "../../wii-sync/source/perms.h"

#ifndef DUMP_SERVER
#define DUMP_SERVER "http://192.168.1.15:8092"
#endif
#define CHUNK 0x20000

static const char *files[] = {
    "/shared2/sys/NANDBOOTINFO",
    "/shared2/wc24/misc.bin",
    "/shared2/wc24/nwc24msg.cfg",
    "/shared2/wc24/mbox/wc24recv.ctl",
    "/shared2/wc24/mbox/wc24recv.mbx",
};
static u8 buf[CHUNK] ATTRIBUTE_ALIGN(32);

static void send_file(const char *path)
{
    const char *name = strrchr(path, '/') + 1;
    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd < 0) { printf("%s: cannot open (%d)\n", name, (int)fd); return; }
    unsigned total = 0;
    s32 n;
    while ((n = ISFS_Read(fd, buf, CHUNK)) > 0) {
        char url[128];
        int ok = 0;
        snprintf(url, sizeof(url), "%s/%s/%u", DUMP_SERVER, name, total);
        for (int t = 0; t < 3 && !ok; t++) {
            http_response_t r;
            memset(&r, 0, sizeof(r));
            if (!http_request("PUT", url, "application/octet-stream", buf, n, &r)) {
                ok = r.status == 201;
                http_free(&r);
            }
        }
        if (!ok) { printf("%s: sending failed at %u\n", name, total); break; }
        total += n;
    }
    if (n < 0) printf("%s: read error %d\n", name, (int)n);
    ISFS_Close(fd);
    printf("%s: %u bytes sent\n", name, total);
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

    printf("\n\nwii-maildump - read-only copy of the mail files\n\n");
    int patched = perms_unlock_nand();
    int isfs = ISFS_Initialize();
    s32 net = -1;
    for (int i = 0; i < 60 && net < 0; i++) {
        net = net_init();
        if (net < 0) usleep(500000);
    }
    printf("IOS%d patched=%d isfs=%d net=%d\n", (int)IOS_GetVersion(), patched, isfs, (int)net);
    if (isfs >= 0 && net >= 0)
        for (unsigned i = 0; i < sizeof(files) / sizeof(*files); i++) send_file(files[i]);

    printf("\nFinished. Closing in 20 s.\n");
    sleep(20);
    ISFS_Deinitialize();
    return 0;
}
