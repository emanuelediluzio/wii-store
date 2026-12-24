/*
 * Channel diagnostics: shows what IOS reports for every installed channel
 * (ticket views, TMD, content 0 banner read through ES, NAND attributes),
 * so a channel the Wii Menu hides can be compared with ones it shows.
 * The report is printed and also sent over TCP to host:4300 when one listens.
 */
#include <gccore.h>
#include <network.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <wiiuse/wpad.h>

#define REPORT_HOST "192.168.1.15"

static char rep[32768];
static size_t rlen;
static void P(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(rep + rlen, sizeof rep - rlen, fmt, ap);
    va_end(ap);
    if (n > 0) {
        printf("%s", rep + rlen);
        rlen += (size_t)n < sizeof rep - rlen ? (size_t)n : sizeof rep - rlen - 1;
    }
}

static void attr(const char *path)
{
    u32 owner = 0; u16 group = 0; u8 a = 0, op = 0, gp = 0, xp = 0;
    s32 r = ISFS_GetAttr(path, &owner, &group, &a, &op, &gp, &xp);
    if (r < 0) P("   %s: attr err %d\n", path, r);
    else P("   %s: own %08x grp %04x perm %d%d%d a%d\n", path, owner, group, op, gp, xp, a);
}

static void title(u64 tid)
{
    u32 hi = tid >> 32, lo = (u32)tid;
    char id[5] = {lo >> 24, lo >> 16, lo >> 8, lo, 0};
    for (int i = 0; i < 4; i++) if (id[i] < 32 || id[i] > 126) id[i] = '.';
    P("%08x-%08x %s", hi, lo, id);

    u32 nv = 0;
    s32 r = ES_GetNumTicketViews(tid, &nv);
    P(" views %d/%u", r, nv);
    tikview *views = NULL;
    if (r >= 0 && nv) {
        views = memalign(32, sizeof(tikview) * nv);
        r = ES_GetTicketViews(tid, views, nv);
        if (r < 0) P(" getviews %d", r);
    }

    u32 sz = 0;
    r = ES_GetStoredTMDSize(tid, &sz);
    if (r < 0) { P(" tmd %d\n", r); free(views); return; }
    signed_blob *blob = memalign(32, (sz + 31) & ~31);
    r = ES_GetStoredTMD(tid, blob, sz);
    if (r < 0) { P(" tmd %d\n", r); free(blob); free(views); return; }
    tmd *t = SIGNATURE_PAYLOAD(blob);
    P(" ios %u reg %u type %08x grp %04x acc %08x v%u n%u boot%u\n",
      (u32)t->sys_version, t->region, t->title_type, t->group_id, t->access_rights,
      t->title_version, t->num_contents, t->boot_index);
    for (int i = 0; i < t->num_contents && i < 3; i++)
        P("   c%d id %08x idx %u type %04x size %llu\n", i, t->contents[i].cid,
          t->contents[i].index, t->contents[i].type, (unsigned long long)t->contents[i].size);

    if (views && nv) {
        s32 fd = ES_OpenTitleContent(tid, views, 0);
        if (fd < 0) P("   open c0 %d\n", fd);
        else {
            u8 *buf = memalign(32, 0x640);
            r = ES_ReadContent(fd, buf, 0x640);
            ES_CloseContent(fd);
            if (r < 0) P("   read c0 %d\n", r);
            else {
                int at = !memcmp(buf + 0x80, "IMET", 4) ? 0x80 : !memcmp(buf + 0x40, "IMET", 4) ? 0x40 : -1;
                char name[22] = {0};
                if (at > 0)
                    for (int i = 0; i < 21; i++) {
                        u16 ch = buf[at + 0x1c + 84 * 5 + 2 * i] << 8 | buf[at + 0x1c + 84 * 5 + 2 * i + 1];
                        name[i] = ch && ch < 128 ? ch : (ch ? '?' : 0);
                        if (!ch) break;
                    }
                P("   c0 read %d IMET@%x it:'%s' sizes %u/%u/%u\n", r, at, name,
                  at > 0 ? *(u32 *)(buf + at + 12) : 0, at > 0 ? *(u32 *)(buf + at + 16) : 0,
                  at > 0 ? *(u32 *)(buf + at + 20) : 0);
            }
            free(buf);
        }
    }
    free(blob);
    free(views);
}

static void send_report(void)
{
    char ip[16];
    if (if_config(ip, NULL, NULL, true, 10) < 0) { P("net: no network\n"); return; }
    s32 s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(4300);
    inet_aton(REPORT_HOST, &a.sin_addr);
    if (s < 0 || net_connect(s, (struct sockaddr *)&a, sizeof a) < 0) { P("net: report not sent\n"); return; }
    for (size_t o = 0; o < rlen;) {
        s32 n = net_send(s, rep + o, rlen - o, 0);
        if (n <= 0) break;
        o += n;
    }
    net_close(s);
    P("net: report sent (%s)\n", ip);
}

int main(void)
{
    VIDEO_Init();
    WPAD_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    P("Wii Store channel diagnostics (IOS%d v%d)\n", IOS_GetVersion(), IOS_GetRevision());
    u32 n = 0;
    s32 r = ES_GetNumTitles(&n);
    if (r < 0 || !n) P("ES_GetNumTitles %d\n", r);
    else {
        u64 *list = memalign(32, (n * 8 + 31) & ~31);
        r = ES_GetTitles(list, n);
        for (u32 i = 0; r >= 0 && i < n; i++)
            if ((list[i] >> 32) == 0x00010001 || (list[i] >> 32) == 0x00010008) title(list[i]);
        free(list);
    }

    ISFS_Initialize();
    attr("/title/00010001/57535451/content/title.tmd");
    attr("/title/00010001/57535451/content/00000000.app");
    attr("/title/00010001/57535451/content/00000001.app");
    attr("/title/00010001/57535451/data");
    attr("/ticket/00010001/57535451.tik");
    attr("/title/00010001/4c554c5a/content/00000000.app");
    attr("/title/00010001/4c554c5a/data");
    attr("/ticket/00010001/4c554c5a.tik");
    ISFS_Deinitialize();

    send_report();
    P("\nPress HOME (or A) to go back.\n");
    for (;;) {
        WPAD_ScanPads();
        u32 d = WPAD_ButtonsDown(0);
        if (d & (WPAD_BUTTON_HOME | WPAD_BUTTON_A)) break;
        VIDEO_WaitVSync();
    }
    exit(0);
}
