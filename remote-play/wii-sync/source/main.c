/*
 * wii-remote-play sync homebrew.
 *
 * Runs when the Wii is woken remotely (or by hand from the Homebrew Channel):
 * uploads the saves that changed, writes back the progress made in Dolphin,
 * then goes back to standby if the server says this was a remote wake.
 * The TV may be off, so it never waits for input forever.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <gccore.h>
#include <network.h>
#include <fat.h>
#include <ogc/isfs.h>
#include <ogc/machine/processor.h>
#include <wiiuse/wpad.h>
#include "http.h"
#include "perms.h"
#include "saves.h"
#include "sync.h"

void nand_set_backup_dir(const char *dir);

#define APP_DIR "apps/wii-remote-play"

static FILE *logfile;
static char server[128];
static int online;          /* also send each line to the server */

/* tools/wiiload.py overwrites this with the server address before sending,
 * so it does not matter whether the loader passes arguments on. */
static volatile char baked[128] __attribute__((used)) = "@WRP_SERVER@";

static void send_line(const char *msg)
{
    char url[192], body[256], clean[180];
    int n = 0;
    for (; msg[n] && n < (int)sizeof(clean) - 1; n++)
        clean[n] = msg[n] == '"' || msg[n] == '\\' || (unsigned char)msg[n] < 0x20 ? ' ' : msg[n];
    clean[n] = '\0';
    snprintf(url, sizeof(url), "%s/api/v1/devices/wii/log", server);
    snprintf(body, sizeof(body), "{\"line\":\"%s\"}", clean);
    http_response_t r;
    if (!http_request("POST", url, "application/json", body, strlen(body), &r))
        http_free(&r);
}

static void status(const char *msg)
{
    printf("  %s\n", msg);
    SYS_Report("wrp: %s\n", msg);
    if (logfile) { fprintf(logfile, "%s\n", msg); fflush(logfile); }
    if (online) send_line(msg);
}

/* what decides whether this console lets us read the saves */
static void diagnose(int patched, int isfs)
{
    static u32 num ATTRIBUTE_ALIGN(32);
    char line[160];
    num = 0;
    s32 rc = isfs < 0 ? isfs : ISFS_ReadDir("/title/00010000", NULL, &num);
    snprintf(line, sizeof(line), "IOS%d AHBPROT=%08x patched=%d isfs=%d readdir=%d titles=%u",
             (int)IOS_GetVersion(), (unsigned)read32(0xCD800064), patched, isfs, (int)rc, (unsigned)num);
    status(line);
}

static void video_init(void)
{
    VIDEO_Init();
    GXRModeObj *rmode = VIDEO_GetPreferredMode(NULL);
    void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    VIDEO_WaitVSync();
    printf("\x1b[3;0H  Wii Remote Play - syncing your saves\n\n");
}

/* reads "server = ..." from the first drive that has a config; returns its root */
static const char *read_config(char *server, int len)
{
    static const char *roots[] = {"sd:/", "usb:/"};
    for (int i = 0; i < 2; i++) {
        char path[96], line[256];
        snprintf(path, sizeof(path), "%s" APP_DIR "/config.ini", roots[i]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        while (fgets(line, sizeof(line), f))
            if (sscanf(line, " server = %127s", server) == 1) break;
        fclose(f);
        server[len - 1] = '\0';
        if (*server) return roots[i];
    }
    return NULL;
}

/* true if B was pressed within `seconds` */
static int cancelled(int seconds)
{
    for (int i = 0; i < seconds * 60; i++) {
        WPAD_ScanPads();
        if (WPAD_ButtonsDown(0) & (WPAD_BUTTON_B | WPAD_BUTTON_HOME)) return 1;
        VIDEO_WaitVSync();
    }
    return 0;
}

int main(int argc, char **argv)
{
    video_init();
    WPAD_Init();
    fatInitDefault();

    /* A server address given as argument (tools/wiiload.py) needs no config
     * file, so the app can be tried without touching the SD card. */
    const char *root = NULL;
    for (int i = 1; i < argc; i++)
        if (!strncmp(argv[i], "http://", 7)) {
            snprintf(server, sizeof(server), "%s", argv[i]);
            root = "sd:/";      /* log and backups, if a card is there */
        }
    if (!root) {
        char url[sizeof(baked)];
        for (size_t i = 0; i < sizeof(url); i++) url[i] = baked[i];
        url[sizeof(url) - 1] = '\0';
        if (!strncmp(url, "http://", 7)) {
            snprintf(server, sizeof(server), "%s", url);
            root = "sd:/";
        }
    }
    {
        char line[64];
        snprintf(line, sizeof(line), "argc=%d server=%s", argc, *server ? "given" : "from config");
        status(line);
    }
    if (!root) root = read_config(server, sizeof(server));
    if (!root) {
        status("Missing " APP_DIR "/config.ini on SD or USB.");
        cancelled(30);
        return 1;
    }

    /* log and backups only on a drive that is really mounted: mkdir() on a
     * missing device crashes libogc (seen on a console with no SD card) */
    static const char *all[] = {"sd:/", "usb:/"};
    static const char *drives[2];
    int ndrives = 0;
    for (int i = 0; i < 2; i++) {
        DIR *d = opendir(all[i]);
        if (!d) continue;
        closedir(d);
        drives[ndrives++] = all[i];
    }

    char path[128] = "", card_backups[128] = "";
    if (ndrives) {
        snprintf(path, sizeof(path), "%sapps", drives[0]);
        mkdir(path, 0777);
        snprintf(path, sizeof(path), "%s" APP_DIR, drives[0]);
        mkdir(path, 0777);
        snprintf(path, sizeof(path), "%s" APP_DIR "/last.log", drives[0]);
        logfile = fopen(path, "w");
        snprintf(path, sizeof(path), "%s" APP_DIR "/backups", drives[0]);
        mkdir(path, 0777);
        snprintf(card_backups, sizeof(card_backups), "%s" APP_DIR "/backups/cards", drives[0]);
        char line[64];
        snprintf(line, sizeof(line), "Drive for log and backups: %s", drives[0]);
        status(line);
    } else {
        status("No SD or USB drive: saves are only read, nothing is written.");
    }
    nand_set_backup_dir(path);     /* empty = never write to the NAND */
    cards_set_roots(drives, ndrives, card_backups);

    status("Connecting...");
    /* on a real console net_init() answers -EAGAIN for a while */
    int net = -1;
    for (int i = 0; i < 120; i++) {
        net = net_init();
        if (net >= 0) break;
        if (i % 10 == 0) {
            char line[64];
            snprintf(line, sizeof(line), "Network not ready yet (%d)", net);
            status(line);
        }
        usleep(500000);
    }

    wrp_sync_result_t res = {0};
    if (net < 0) {
        status("No network.");
    } else {
        online = 1;
        status("Connected.");
        int patched = perms_unlock_nand();
        int isfs = ISFS_Initialize();
        diagnose(patched, isfs);
        if (isfs < 0) {
            status("Cannot open the NAND.");
        } else {
            int rc = sync_run(server, &res, status);
            char line[160];
            snprintf(line, sizeof(line), "Done: %d sent, %d received, %d conflicts, %d skipped, %d errors%s",
                     res.uploaded, res.downloaded, res.conflicts, res.skipped, res.errors,
                     rc ? " (failed)" : "");
            status(line);
            ISFS_Deinitialize();
        }
    }

    int standby = res.standby;
    status(standby ? "Back to standby in 10 s (B to stay on)" : "Closing in 15 s");
    if (cancelled(standby ? 10 : 15)) standby = 0;
    if (logfile) fclose(logfile);
    fatUnmount("sd:");
    fatUnmount("usb:");
    if (standby) SYS_ResetSystem(SYS_POWEROFF_IDLE, 0, 0);
#ifdef WRP_CHANNEL
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);    /* no loader to return to */
#endif
    return 0;
}
