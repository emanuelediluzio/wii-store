#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <string.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "ui.h"

#define PAGE 16

static void *xfb;
static GXRModeObj *rmode;

static void cls(void) { printf("\x1b[2J\x1b[2;0H"); }

void ui_init(void)
{
    VIDEO_Init();
    WPAD_Init();
    PAD_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
}

static ws_button_t map(u32 d)
{
    if (d & WPAD_BUTTON_UP)    return BTN_UP;
    if (d & WPAD_BUTTON_DOWN)  return BTN_DOWN;
    if (d & WPAD_BUTTON_LEFT)  return BTN_LEFT;
    if (d & WPAD_BUTTON_RIGHT) return BTN_RIGHT;
    if (d & WPAD_BUTTON_A)     return BTN_A;
    if (d & WPAD_BUTTON_B)     return BTN_B;
    if (d & WPAD_BUTTON_HOME)  return BTN_HOME;
    if (d & WPAD_BUTTON_PLUS)  return BTN_PLUS;
    if (d & WPAD_BUTTON_MINUS) return BTN_MINUS;
    if (d & WPAD_BUTTON_1)     return BTN_1;
    if (d & WPAD_BUTTON_2)     return BTN_2;
    return BTN_NONE;
}

static ws_button_t map_gc(u16 d)
{
    if (d & PAD_BUTTON_UP)    return BTN_UP;
    if (d & PAD_BUTTON_DOWN)  return BTN_DOWN;
    if (d & PAD_BUTTON_LEFT)  return BTN_LEFT;
    if (d & PAD_BUTTON_RIGHT) return BTN_RIGHT;
    if (d & PAD_BUTTON_A)     return BTN_A;
    if (d & PAD_BUTTON_B)     return BTN_B;
    if (d & PAD_BUTTON_START) return BTN_HOME;
    if (d & PAD_TRIGGER_R)    return BTN_PLUS;
    if (d & PAD_TRIGGER_L)    return BTN_MINUS;
    if (d & PAD_BUTTON_X)     return BTN_1;
    if (d & PAD_BUTTON_Y)     return BTN_2;
    return BTN_NONE;
}

ws_button_t ui_poll_button(void)
{
    WPAD_ScanPads();
    ws_button_t b = map(WPAD_ButtonsDown(0));
    if (b != BTN_NONE) return b;
    PAD_ScanPads();
    return map_gc(PAD_ButtonsDown(0));
}

ws_button_t ui_wait_button(void)
{
    ws_button_t b;
    while ((b = ui_poll_button()) == BTN_NONE) VIDEO_WaitVSync();
    return b;
}

void ui_message(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

static void gib(uint64_t b, char *out, int n)
{
    snprintf(out, n, "%.2f GiB", (double)b / (1ULL << 30));
}

bool ui_input_text(const char *prompt, char *buf, int max_len)
{
    static const char charset[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";
    const int nchars = (int)(sizeof(charset) - 1);
    int pos = 0;
    int len = (int)strlen(buf);

    for (;;) {
        cls();
        printf("wii-store  -  %s\n\n", prompt);
        printf(" Query: [%s_]\n\n", buf);
        printf(" Pick char: ");
        for (int i = 0; i < nchars; i++) {
            if (i == pos) printf("[%c]", charset[i] == ' ' ? '_' : charset[i]);
            else printf(" %c ", charset[i] == ' ' ? '_' : charset[i]);
            if ((i + 1) % 13 == 0) printf("\n            ");
        }
        printf("\n\n LEFT/RIGHT = char   A = add   B = backspace   + = search   - = clear   HOME = cancel\n");

        switch (ui_wait_button()) {
        case BTN_LEFT:  pos = (pos + nchars - 1) % nchars; break;
        case BTN_RIGHT: pos = (pos + 1) % nchars; break;
        case BTN_UP:    pos = (pos + nchars - 13) % nchars; break;
        case BTN_DOWN:  pos = (pos + 13) % nchars; break;
        case BTN_A:
            if (len < max_len - 1) {
                buf[len++] = charset[pos];
                buf[len] = '\0';
            }
            break;
        case BTN_B:
            if (len > 0) buf[--len] = '\0';
            break;
        case BTN_MINUS:
            len = 0;
            buf[0] = '\0';
            break;
        case BTN_PLUS:
            return true;
        case BTN_HOME:
            return false;
        default: break;
        }
    }
}

int ui_select_device(ws_storage_t devs[DEV_COUNT])
{
    int sel = 0;
    for (;;) {
        cls();
        printf("wii-store  -  select target drive\n\n");
        for (int i = 0; i < DEV_COUNT; i++) {
            char fr[24] = "-";
            if (devs[i].mounted) gib(devs[i].free_bytes, fr, sizeof(fr));
            printf(" %c %-4s %s  free: %s\n", i == sel ? '>' : ' ',
                   devs[i].name, devs[i].mounted ? "ready   " : "missing ", fr);
        }
        printf("\n A = select   HOME = exit\n");
        switch (ui_wait_button()) {
        case BTN_UP:   sel = (sel + DEV_COUNT - 1) % DEV_COUNT; break;
        case BTN_DOWN: sel = (sel + 1) % DEV_COUNT; break;
        case BTN_A:    if (devs[sel].mounted) return sel; break;
        case BTN_HOME: case BTN_B: return -1;
        default: break;
        }
    }
}

int ui_select_mode(const ws_storage_t *dev, bool desktop)
{
    int sel = 0;
    int count = desktop ? 2 : 4;
    const char *modes[4] = {
        "Games Library (home server -> WBFS/ISO)",
        desktop ? "Manage Installed (games, saves, apps)" : "Remote Queue (sent from PC / Tailscale)",
        "Homebrew Apps (Open Shop Channel)",
        "Manage Installed (games, apps, covers, cheats)"
    };
    for (;;) {
        cls();
        printf("wii-store  -  target: %s\n\n", dev->name);
        for (int i = 0; i < count; i++)
            printf(" %c %s\n", i == sel ? '>' : ' ', modes[i]);
        printf("\n A = open   B = change drive   HOME = exit\n");
        switch (ui_wait_button()) {
        case BTN_UP:   sel = (sel + count - 1) % count; break;
        case BTN_DOWN: sel = (sel + 1) % count; break;
        case BTN_A:    return desktop && sel == 1 ? 3 : sel;
        case BTN_B:    return -2;
        case BTN_HOME: return -1;
        default: break;
        }
    }
}

int ui_game_list(const ws_catalog_t *cat, int sel,
                 const ws_storage_t *dev, const char *query, const char *cat_filter)
{
    if (sel >= cat->count && cat->count > 0) sel = cat->count - 1;
    if (sel < 0) sel = 0;
    for (;;) {
        cls();
        printf("wii-store [Games] (%d) -> %s | Cat: %s | Search: %s\n\n",
               cat->count, dev->name,
               (cat_filter && cat_filter[0]) ? cat_filter : "ALL",
               (query && query[0]) ? query : "-");
        if (cat->count == 0) {
            printf(" (No games match your filter.)\n");
        } else {
            int top = sel - sel % PAGE;
            for (int i = top; i < cat->count && i < top + PAGE; i++) {
                const ws_game_t *g = &cat->games[i];
                printf(" %c %s  %-38.38s %s\n", i == sel ? '>' : ' ',
                       g->id, g->title,
                       storage_game_installed(dev, g->id) ? "[installed]" : "");
            }
        }
        printf("\n A=details  1=search  LEFT/RIGHT=category  +/-=page  B=back  HOME=exit\n");
        switch (ui_wait_button()) {
        case BTN_UP:    if (sel > 0) sel--; break;
        case BTN_DOWN:  if (sel < cat->count - 1) sel++; break;
        case BTN_PLUS:  if (cat->count > 0) sel = sel + PAGE < cat->count ? sel + PAGE : cat->count - 1; break;
        case BTN_MINUS: sel = sel - PAGE > 0 ? sel - PAGE : 0; break;
        case BTN_A:     if (cat->count > 0) return sel; break;
        case BTN_1:     return -3;
        case BTN_LEFT:  return -4;
        case BTN_RIGHT: return -5;
        case BTN_B:     return -2;
        case BTN_HOME:  return -1;
        default: break;
        }
    }
}

bool ui_game_detail(const ws_game_t *g, const ws_storage_t *dev, bool installed)
{
    char sz[24], fr[24];
    gib(g->size, sz, sizeof(sz));
    gib(dev->free_bytes, fr, sizeof(fr));
    cls();
    printf("%s\n\n", g->title);
    printf(" ID:       %s   Category: %s\n", g->id, g->category);
    printf(" Platform: %s   Region:   %s\n", g->platform, g->region);
    printf(" Size:     %s   Free on %s: %s\n", sz, dev->name, fr);
    printf(" Status:   %s\n\n", installed ? "already installed" : "not installed");
    printf(" A = %s   B = back\n", installed ? "reinstall" : "install");
    for (;;) {
        ws_button_t b = ui_wait_button();
        if (b == BTN_A) return true;
        if (b == BTN_B || b == BTN_HOME) return false;
    }
}

int ui_hb_list(const ws_hb_catalog_t *cat, int sel,
               const ws_storage_t *dev, const char *query, const char *cat_filter)
{
    if (sel >= cat->count && cat->count > 0) sel = cat->count - 1;
    if (sel < 0) sel = 0;
    for (;;) {
        cls();
        printf("wii-store [Homebrew OSC] (%d) -> %s | Cat: %s | Search: %s\n\n",
               cat->count, dev->name,
               (cat_filter && cat_filter[0]) ? cat_filter : "ALL",
               (query && query[0]) ? query : "-");
        if (cat->count == 0) {
            printf(" (No homebrew apps match your filter.)\n");
        } else {
            int top = sel - sel % PAGE;
            for (int i = top; i < cat->count && i < top + PAGE; i++) {
                const ws_homebrew_t *a = &cat->apps[i];
                printf(" %c %-28.28s [%-10.10s] %s\n", i == sel ? '>' : ' ',
                       a->display_name, a->category, a->author);
            }
        }
        printf("\n A=details  1=search  LEFT/RIGHT=category  +/-=page  B=back  HOME=exit\n");
        switch (ui_wait_button()) {
        case BTN_UP:    if (sel > 0) sel--; break;
        case BTN_DOWN:  if (sel < cat->count - 1) sel++; break;
        case BTN_PLUS:  if (cat->count > 0) sel = sel + PAGE < cat->count ? sel + PAGE : cat->count - 1; break;
        case BTN_MINUS: sel = sel - PAGE > 0 ? sel - PAGE : 0; break;
        case BTN_A:     if (cat->count > 0) return sel; break;
        case BTN_1:     return -3;
        case BTN_LEFT:  return -4;
        case BTN_RIGHT: return -5;
        case BTN_B:     return -2;
        case BTN_HOME:  return -1;
        default: break;
        }
    }
}

bool ui_hb_detail(const ws_homebrew_t *hb, const ws_storage_t *dev)
{
    cls();
    printf("%s (%s)\n\n", hb->display_name, hb->name);
    printf(" Category: %s\n", hb->category);
    printf(" Author:   %s\n", hb->author);
    printf(" Size:     %llu KiB\n", (unsigned long long)(hb->archive_size >> 10));
    printf(" Target:   %sapps/%s/\n\n", dev->root, hb->name);
    printf(" %s\n\n", hb->short_desc);
    printf(" A = install   B = back\n");
    for (;;) {
        ws_button_t b = ui_wait_button();
        if (b == BTN_A) return true;
        if (b == BTN_B || b == BTN_HOME) return false;
    }
}

int ui_installed_list(const ws_installed_t *items, int count, int sel,
                      const ws_storage_t *dev)
{
    if (sel >= count && count > 0) sel = count - 1;
    if (sel < 0) sel = 0;
    char fr[24];
    gib(dev->free_bytes, fr, sizeof(fr));
    for (;;) {
        cls();
        printf("wii-store [Installed on %s] (%d items) | Free: %s\n\n",
               dev->name, count, fr);
        if (count == 0) {
            printf(" (Nothing installed on %s yet.)\n", dev->name);
        } else {
            int top = sel - sel % PAGE;
            for (int i = top; i < count && i < top + PAGE; i++) {
                const ws_installed_t *it = &items[i];
                double mib = (double)it->size_bytes / (1ULL << 20);
                printf(" %c [%-8.8s] %-6.6s %-30.30s %6.0f MiB\n",
                       i == sel ? '>' : ' ', it->platform,
                       it->id[0] ? it->id : "-", it->name, mib);
            }
        }
        printf("\n A = manage   +/- = page   B = back   HOME = exit\n");
        switch (ui_wait_button()) {
        case BTN_UP:    if (sel > 0) sel--; break;
        case BTN_DOWN:  if (sel < count - 1) sel++; break;
        case BTN_PLUS:  if (count > 0) sel = sel + PAGE < count ? sel + PAGE : count - 1; break;
        case BTN_MINUS: sel = sel - PAGE > 0 ? sel - PAGE : 0; break;
        case BTN_A:     if (count > 0) return sel; break;
        case BTN_B:     return -2;
        case BTN_HOME:  return -1;
        default: break;
        }
    }
}

int ui_installed_detail(const ws_installed_t *item, bool desktop)
{
    cls();
    printf("%s\n\n", item->name);
    printf(" Type: %s   ID: %s\n", item->platform, item->id[0] ? item->id : "-");
    printf(" Size: %.2f GiB\n", (double)item->size_bytes / (1ULL << 30));
    printf(" Path: %s\n\n", item->path);
    if (item->id[0] && desktop) {
        printf(" Left = back up save to PC    Right = restore save\n");
    } else if (item->id[0]) {
        printf(" 1 = download cover (GameTDB)\n");
        printf(" 2 = download cheat codes (txtcodes)\n");
    }
    printf(" - = DELETE from drive   B = back\n");
    for (;;) {
        ws_button_t b = ui_wait_button();
        if (desktop && item->id[0] && b == BTN_LEFT) return 4;
        if (desktop && item->id[0] && b == BTN_RIGHT) return 5;
        if (!desktop && item->id[0] && b == BTN_1) return 1;
        if (!desktop && item->id[0] && b == BTN_2) return 2;
        if (b == BTN_MINUS) {
            printf("\n Confirm delete '%s'? A = YES, B = NO\n", item->name);
            for (;;) {
                ws_button_t c = ui_wait_button();
                if (c == BTN_A) return 3;
                if (c == BTN_B || c == BTN_HOME) return 0;
            }
        }
        if (b == BTN_B || b == BTN_HOME) return 0;
    }
}

int ui_progress(uint64_t done, uint64_t total, void *user)
{
    (void)user;
    static int last = -1;
    int pct = total ? (int)(done * 100 / total) : 0;
    if (pct != last) {
        last = pct;
        printf("\r Download: %3d%%  (%llu / %llu KiB)   B = cancel ",
               pct, (unsigned long long)(done >> 10), (unsigned long long)(total >> 10));
        fflush(stdout);
    }
    return ui_poll_button() == BTN_B;
}
