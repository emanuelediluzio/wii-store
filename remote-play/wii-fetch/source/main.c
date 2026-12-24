/*
 * Downloads wii-bootpick (boot.dol, meta.xml) from the home computer to
 * usb:/apps/wrp-bootpick, where Priiloader can find it. Touches only that
 * folder on the USB drive (or SD card), never the NAND.
 */
#include <fat.h>
#include <gccore.h>
#include <network.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../wii-sync/source/http.h"

#ifndef FETCH_SERVER
#define FETCH_SERVER "http://192.168.1.15:8092"
#endif

static int fetch(const char *dir, const char *name)
{
    char url[160], path[160];
    http_response_t r;
    memset(&r, 0, sizeof(r));
    snprintf(url, sizeof(url), "%s/%s", FETCH_SERVER, name);
    if (http_request("GET", url, NULL, NULL, 0, &r)) { printf("%s: no answer\n", name); return -1; }
    int bad = -1;
    char *back = malloc(r.len + 1);
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (r.status == 200 && r.len && back) {
        FILE *f = fopen(path, "wb");
        if (f) {
            size_t n = fwrite(r.body, 1, r.len, f);
            if (!fclose(f) && n == r.len && (f = fopen(path, "rb"))) {
                n = fread(back, 1, r.len + 1, f);
                fclose(f);
                bad = n == r.len && !memcmp(back, r.body, n) ? 0 : -1;
            }
        }
    }
    printf("%s: %s (%u bytes, HTTP %d)\n", path, bad ? "FAILED" : "copied and read back", (unsigned)r.len, r.status);
    free(back);
    http_free(&r);
    return bad;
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

    printf("\n\nwii-fetch - copy Remote Play Boot to the USB drive\n\n");
    s32 net = -1;
    for (int i = 0; i < 60 && net < 0; i++) {
        net = net_init();
        if (net < 0) usleep(500000);
    }
    char dir[64] = "";
    static const char *roots[] = {"usb:", "sd:"};
    struct stat st;
    fatInitDefault();
    for (int i = 0; i < 2 && !*dir; i++) {
        snprintf(dir, sizeof(dir), "%s/", roots[i]);
        if (stat(dir, &st)) { *dir = 0; continue; }
        snprintf(dir, sizeof(dir), "%s/apps", roots[i]);
        mkdir(dir, 0777);
        snprintf(dir, sizeof(dir), "%s/apps/wrp-bootpick", roots[i]);
        mkdir(dir, 0777);
    }
    printf("net=%d folder=%s\n", (int)net, *dir ? dir : "none");
    int ok = net >= 0 && *dir && !fetch(dir, "boot.dol") && !fetch(dir, "meta.xml");
    printf("\n%s\nClosing in 30 s.\n", ok ? "DONE." : "NOT DONE.");
    sleep(30);
    fatUnmount("sd:");
    fatUnmount("usb:");
    return 0;
}
