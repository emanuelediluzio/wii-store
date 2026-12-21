#include "ui.h"
#include "artwork.h"
#include "paint.h"
#include <gccore.h>
#include <math.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wiiuse/wpad.h>

void ui_init(void)
{
    paint_init();
    PAD_Init();
    WPAD_Init();
    WPAD_SetDataFormat(WPAD_CHAN_0, WPAD_FMT_BTNS_ACC_IR);
    WPAD_SetVRes(WPAD_CHAN_0, 640, 480);
}

static ws_button_t map(u32 d)
{
    if (d & WPAD_BUTTON_UP)
        return BTN_UP;
    if (d & WPAD_BUTTON_DOWN)
        return BTN_DOWN;
    if (d & WPAD_BUTTON_LEFT)
        return BTN_LEFT;
    if (d & WPAD_BUTTON_RIGHT)
        return BTN_RIGHT;
    if (d & WPAD_BUTTON_A)
        return BTN_A;
    if (d & WPAD_BUTTON_B)
        return BTN_B;
    if (d & WPAD_BUTTON_HOME)
        return BTN_HOME;
    if (d & WPAD_BUTTON_PLUS)
        return BTN_PLUS;
    if (d & WPAD_BUTTON_MINUS)
        return BTN_MINUS;
    if (d & WPAD_BUTTON_1)
        return BTN_1;
    if (d & WPAD_BUTTON_2)
        return BTN_2;
    return BTN_NONE;
}

static ws_button_t map_gc(u16 d)
{
    if (d & PAD_BUTTON_UP)
        return BTN_UP;
    if (d & PAD_BUTTON_DOWN)
        return BTN_DOWN;
    if (d & PAD_BUTTON_LEFT)
        return BTN_LEFT;
    if (d & PAD_BUTTON_RIGHT)
        return BTN_RIGHT;
    if (d & PAD_BUTTON_A)
        return BTN_A;
    if (d & PAD_BUTTON_B)
        return BTN_B;
    if (d & PAD_BUTTON_START)
        return BTN_HOME;
    if (d & PAD_TRIGGER_R)
        return BTN_PLUS;
    if (d & PAD_TRIGGER_L)
        return BTN_MINUS;
    if (d & PAD_BUTTON_X)
        return BTN_1;
    if (d & PAD_BUTTON_Y)
        return BTN_2;
    return BTN_NONE;
}

ws_button_t ui_poll_button(void)
{
    WPAD_ScanPads();
    PAD_ScanPads();
    pointer_read();
    // A screen transition can poll twice in one retrace. Only accept a fresh
    // press, including when a trigger is held across an install confirmation.
    static u16 last_gc;
    static u32 last_wii;
    static u64 last_action;
    u16 pad = PAD_ButtonsHeld(0);
    u32 remote = WPAD_ButtonsHeld(0);
    ws_button_t gc = map_gc(pad & ~last_gc);
    ws_button_t b = map(remote & ~last_wii);
    last_gc = pad;
    last_wii = remote;
    if (gc == BTN_A || b == BTN_A) {
        u64 now = gettime();
        if (last_action && ticks_to_millisecs(now - last_action) < 150)
            return BTN_NONE;
        last_action = now;
    }
    if (gc != BTN_NONE || (b >= BTN_UP && b <= BTN_RIGHT))
        pointer_hide();
    return gc == BTN_NONE ? b : gc;
}

ws_button_t ui_wait_button(void)
{
    ws_button_t b;
    while ((b = ui_poll_button()) == BTN_NONE)
        VIDEO_WaitVSync();
    return b;
}

static int clamp(int x, int n) { return x < 0 || !n ? 0 : x >= n ? n - 1 : x; }
static float ease(int age)
{
    float t = fmaxf(0, 1 - age / 12.f);
    return 1 - t * t * t;
}
static void foot(void)
{
    box(0, 421, 640, 59, 0, 0x19547c20);
    box(0, 423, 640, 57, 0, WHITE);
}

void ui_message(const char *fmt, ...)
{
    char buf[640];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    background("Status", NULL);
    panel(42, 120, 556, 220, 24, false);
    int line = 0;
    char *save = NULL;
    for (char *s = strtok_r(buf, "\n", &save); s && line < 6; s = strtok_r(NULL, "\n", &save)) {
        center(320, 173 + line * 28, line ? 16 : 21, line ? MUTED : INK, s, 524);
        line++;
    }
    present();
}

int ui_progress(uint64_t done, uint64_t total, void *user)
{
    (void)user;
    static int last = -1;
    int pct = total ? (int)(done * 100 / total) : 0;
    if (pct != last) {
        char size[72];
        snprintf(size, sizeof size, "%.1f / %.1f MiB    %d%%", done / 1048576., total / 1048576.,
                 pct);
        last = pct;
        background("Transfer", NULL);
        panel(58, 135, 524, 182, 24, false);
        center(320, 163, 26, INK, "Downloading", 480);
        box(100, 217, 440, 14, 7, 0xd7e9f8ff);
        box(100, 217, 4.4f * pct, 14, 7, AQUA);
        center(320, 254, 19, MUTED, size, 480);
        foot();
        badge(275, 439, "B", "Cancel");
        present();
    }
    return ui_poll_button() == BTN_B;
}

static void icon(int kind, float cx, float y)
{
    if (kind == 0) {
        box(cx - 27, y, 54, 64, 7, BLUE);
        for (int i = 0; i < 5; i++)
            box(cx - 19 + i * 8, y + 5, 5, 16, 2, WHITE);
        box(cx - 22, y + 26, 44, 32, 5, 0x83deffff);
        center(cx, y + 31, 19, INK, "SD", 44);
    } else if (kind == 1) {
        box(cx - 23, y, 46, 28, 4, 0x6295bfff);
        box(cx - 14, y + 7, 9, 10, 2, WHITE);
        box(cx + 5, y + 7, 9, 10, 2, WHITE);
        box(cx - 31, y + 23, 62, 43, 9, BLUE);
        box(cx - 13, y + 48, 26, 6, 3, AQUA);
    } else if (kind == 2) {
        for (int i = 0; i < 3; i++) {
            int top = y + (i == 1 ? 0 : 9);
            box(cx - 39 + i * 28, top, 23, 55, 4, i == 1 ? BLUE : AQUA);
            box(cx - 34 + i * 28, top + 7, 13, 4, 2, WHITE);
            box(cx - 34 + i * 28, top + 40, 8, 8, 4, WHITE);
        }
    } else {
        box(cx - 34, y, 68, 64, 10, BLUE);
        box(cx - 22, y, 40, 26, 4, 0xb3ecffff);
        box(cx + 4, y + 4, 8, 18, 2, BLUE);
        box(cx - 22, y + 34, 44, 30, 4, WHITE);
        for (int i = 0; i < 2; i++)
            box(cx - 14, y + 41 + i * 9, 28, 3, 1, AQUA);
    }
}

static int choice(const ws_storage_t *dev, const ws_storage_t *drives)
{
    int sel = drives && !drives[0].mounted ? 1 : 0;
    unsigned start = ticks;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1;
        for (int i = 0; i < 2; i++)
            if (hit(64 + i * 268, 156, 244, 206))
                hover = i;
        if (hover >= 0)
            sel = hover;
        if (b >= BTN_UP && b <= BTN_RIGHT)
            sel ^= 1;
        if (b == BTN_HOME)
            return -1;
        if (b == BTN_B || (b == BTN_A && hit(455, 420, 173, 60)))
            return -2;
        if (b == BTN_A && (!pointing() || hover >= 0) && (!drives || drives[sel].mounted))
            return sel;
        background(drives ? "Storage" : "Home", dev);
        center(320, 92, 29, INK, drives ? "Choose a destination" : "What would you like to do?",
               550);
        for (int i = 0; i < 2; i++) {
            int cx = 186 + i * 268;
            float y = 164 - 8 * (sel == i) + 18 * (1 - ease(ticks - start));
            panel(cx - 122, y, 244, 198, 23, i == sel);
            icon(i + (drives ? 0 : 2), cx, y + 31);
            const char *name =
                drives ? (i ? "USB drive" : "SD card") : (i ? "Manage installed" : "Game library");
            char sub[80];
            if (drives) {
                if (drives[i].mounted)
                    snprintf(sub, sizeof sub, "%.2f GiB available",
                             drives[i].free_bytes / 1073741824.);
                else
                    strcpy(sub, "Not connected");
            } else
                strcpy(sub, i ? "Games, apps and saves" : "Browse shared folders");
            center(cx, y + 113, 23, INK, name, 222);
            center(cx, y + 150, 16, MUTED, sub, 224);
        }
        foot();
        badge(46, 439, "A", "Select");
        badge(476, 439, "B", drives ? "Exit" : "Storage");
        present();
    }
}
int ui_select_device(ws_storage_t devs[DEV_COUNT]) { return choice(NULL, devs); }

static int menu(const char *title, const ws_storage_t *dev, const char **labels, int count,
                int selected, bool danger)
{
    for (;;) {
        ws_button_t b = ui_poll_button();
        int step = count > 4 ? 58 : 62;
        int top = (count > 4 ? 254 : 240) - count * step / 2, hover = -1;
        for (int i = 0; i < count; i++)
            if (hit(94, top + i * step, 452, 50))
                hover = i;
        if (hover >= 0)
            selected = hover;
        if (b == BTN_DOWN)
            selected = (selected + 1) % count;
        if (b == BTN_UP)
            selected = (selected + count - 1) % count;
        if (b == BTN_A && hit(460, 423, 160, 57))
            return -2;
        if (b == BTN_A && (!pointing() || hover >= 0))
            return selected;
        if (b == BTN_B)
            return -2;
        if (b == BTN_HOME)
            return -1;
        background("Menu", dev);
        center(320, 73, 23, INK, title, 562);
        for (int i = 0; i < count; i++) {
            int y = top + i * step;
            panel(94, y, 452, 50, 16, i == selected);
            center(320, y + 13, 20, danger && i == count - 1 ? RED : INK, labels[i], 428);
        }
        foot();
        badge(43, 439, "A", "Select");
        badge(513, 439, "B", "Back");
        present();
    }
}

int ui_select_mode(const ws_storage_t *dev, bool desktop)
{
    if (desktop) {
        int k = choice(dev, NULL);
        if (k != 0) return k == 1 ? 3 : k;
        const char *sources[] = {"Shared folders", "Roms Games"};
        int source = menu("Choose a source", dev, sources, 2, 0, false);
        return source == 1 ? 4 : source < 0 ? 5 : 0;
    }
    const char *modes[] = {"Game library", "Remote queue", "Homebrew apps", "Manage installed"};
    return menu("Choose a section", dev, modes, 4, 0, false);
}

#define COLS 5
#define PAGE (COLS * 2)
static void cover(const ws_game_t *g, const char *server, float cx, float y, float h)
{
    GXTexObj *tex = artwork(server, g->id);
    float w = h * 176 / 240;
    if (tex) {
        picture(tex, cx - w / 2, y, w, h, WHITE);
    } else {
        box(cx - w * .42f, y + 8, w * .84f, h - 16, 6, 0xcde6f8ff);
        box(cx - w * .42f, y + 8, 6, h - 16, 3, 0x96caebff);
        center(cx, y + h * .32f, 17, BLUE, g->platform[0] == 'g' ? "GC" : "Wii", w * .7f);
        center(cx, y + h * .57f, 13, INK, g->title, w * .7f);
    }
}
static void page_arrow(int dir, bool available)
{
    float x = dir > 0 ? 604 : 10;
    box(x, 213, 26, 54, 13, available ? BLUE : 0xffffff78);
    for (int i = -7; i <= 7; i++)
        box(x + 11 + dir * (4 - abs(i)), 238 + i, 4, 4, 2, available ? WHITE : 0x9abddfff);
}
static int move_grid(int sel, int count, ws_button_t b, int cols, int page)
{
    if (b == BTN_RIGHT && sel + 1 < count)
        sel++;
    if (b == BTN_LEFT && sel > 0)
        sel--;
    if (b == BTN_UP && sel >= cols)
        sel -= cols;
    if (b == BTN_DOWN && sel + cols < count)
        sel += cols;
    if (b == BTN_PLUS && (sel / page + 1) * page < count)
        sel += page;
    if (b == BTN_MINUS && sel >= page)
        sel -= page;
    return clamp(sel, count);
}

int ui_game_list(const ws_catalog_t *cat, int sel, const ws_storage_t *dev, const char *query,
                 const char *filter, const char *server)
{
    const int count = cat->count;
    sel = clamp(sel, count);
    int page = -1;
    unsigned changed = ticks, entered = ticks;
    bool installed[PAGE] = {0};
    for (;;) {
        ws_button_t b = ui_poll_button();
        int prev = sel;
        int hover = -1;
        for (int i = 0; i < PAGE; i++)
            if (hit(42 + i % COLS * 112, 97 + i / COLS * 138, 106, 135) &&
                sel / PAGE * PAGE + i < count)
                hover = sel / PAGE * PAGE + i;
        if (hover >= 0)
            sel = hover;
        if (b == BTN_A && pointing()) {
            if (hit(450, 421, 160, 59))
                return count ? sel : -2;
            if (hit(0, 193, 40, 90))
                b = BTN_MINUS;
            else if (hit(600, 193, 40, 90))
                b = BTN_PLUS;
            else if (hit(0, 421, 120, 59))
                b = BTN_B;
            else if (hit(130, 421, 130, 59))
                b = BTN_1;
            else if (hit(270, 421, 167, 59))
                b = BTN_2;
            else if (hover < 0)
                b = BTN_NONE;
        }
        if (b == BTN_B)
            return -2;
        if (b == BTN_HOME)
            return -1;
        if (b == BTN_1)
            return -3;
        if (b == BTN_2)
            return -5;
        if (b == BTN_A && count)
            return sel;
        sel = move_grid(sel, count, b, COLS, PAGE);
        if (sel != prev)
            changed = ticks;
        if (sel / PAGE != page) {
            page = sel / PAGE;
            entered = ticks;
            for (int i = 0; i < PAGE && page * PAGE + i < count; i++) {
                const ws_game_t *g = &cat->games[page * PAGE + i];
                installed[i] = !g->directory && storage_game_installed(dev, g->id);
            }
        }
        background(cat->folder_name, dev);
        char info[112];
        snprintf(info, sizeof info, "%d %s   /   %s", count, count == 1 ? "item" : "items",
                 *filter ? filter : "All platforms");
        label(41, 68, 15, MUTED, info, 260);
        if (*query)
            label(294, 68, 15, BLUE, query, 180);
        snprintf(info, sizeof info, "Page %d of %d", page + 1,
                 count ? (count + PAGE - 1) / PAGE : 1);
        center(549, 68, 15, MUTED, info, 115);
        if (!count)
            center(320, 220, 24, MUTED, "No items in this view", 490);
        page_arrow(-1, page > 0);
        page_arrow(1, (page + 1) * PAGE < count);
        int n = count - page * PAGE;
        if (n > PAGE)
            n = PAGE;
        for (int i = 0; i < n; i++) {
            const ws_game_t *g = &cat->games[page * PAGE + i];
            bool active = page * PAGE + i == sel;
            float lift = active ? ease(ticks - changed) : 0;
            float cx = 95 + i % COLS * 112;
            float y = 101 + i / COLS * 138 - 4 * lift + 16 * (1 - ease((int)(ticks - entered) - i));
            float h = 124 + 8 * lift, w = 95 + 6 * lift;
            panel(cx - w / 2, y, w, h, 11, active);
            if (g->directory) {
                folder_icon(cx - 30, y + 22, .79f);
                center(cx, y + 85, 16, INK, g->title, w - 8);
            } else {
                cover(g, server, cx, y - 2, h + 4);
                if (installed[i]) {
                    box(cx + 20, y + 4, 22, 22, 12, 0x04ac83ff);
                    center(cx + 31, y + 4, 18, WHITE, "+", 20);
                }
            }
        }
        if (count) {
            const ws_game_t *g = &cat->games[sel];
            box(40, 379, 560, 35, 18, 0xffffffda);
            label(57, 385, 20, INK, g->title, 403);
            center(531, 388, 15, BLUE,
                   g->directory            ? "Folder"
                   : g->platform[0] == 'g' ? "GameCube"
                                           : "Wii",
                   112);
        }
        foot();
        badge(35, 439, "B", "Back");
        badge(151, 439, "1", "Search");
        badge(285, 439, "2", "Platform");
        badge(471, 439, "A", "Open");
        present();
    }
}

bool ui_game_detail(const ws_game_t *g, const ws_storage_t *dev, bool installed, const char *server)
{
    unsigned start = ticks;
    for (;;) {
        ws_button_t b = ui_poll_button();
        if (b == BTN_HOME || b == BTN_B || (b == BTN_A && hit(20, 422, 146, 58)))
            return false;
        if (b == BTN_A && (!pointing() || hit(284, 312, 268, 52) || hit(450, 422, 160, 58)))
            return true;
        background("Game details", dev);
        panel(46, 92, 548, 301, 25, false);
        float h = 254 + 18 * ease(ticks - start);
        cover(g, server, 163, 242 - h / 2, h);
        label(284, 127, 17, BLUE, g->platform[0] == 'g' ? "NINTENDO GAMECUBE" : "WII", 270);
        game_title(g->title);
        char buf[96];
        if (g->size < (1u << 20))
            snprintf(buf, sizeof buf, "%s    /    %llu bytes", g->id, (unsigned long long)g->size);
        else
            snprintf(buf, sizeof buf, "%s    /    %.2f GiB", g->id, g->size / 1073741824.);
        label(284, 222, 17, MUTED, buf, 278);
        label(284, 256, 16, MUTED,
              installed              ? "Already installed"
              : g->state == ST_READY ? "Ready to install"
                                     : "Prepare on computer",
              281);
        box(284, 312, 268, 52, 26, hit(284, 312, 268, 52) ? 0x008adfff : BLUE);
        center(418, 325, 20, WHITE,
               dev->id == DEV_SD ? (installed ? "Reinstall on SD" : "Install on SD")
                                 : (installed ? "Reinstall on USB" : "Install on USB"),
               240);
        foot();
        badge(40, 439, "B", "Back");
        badge(475, 439, "A", "Install");
        present();
    }
}

bool ui_input_text(const char *prompt, char *buf, int max_len)
{
    const char *keys = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";
    char edit[128];
    snprintf(edit, sizeof edit, "%s", buf);
    int sel = 0;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1;
        for (int i = 0; i < 40; i++)
            if (hit(43 + i % 10 * 56, 148 + i / 10 * 55, 49, 46))
                hover = i;
        if (hover >= 0)
            sel = hover;
        if (b == BTN_HOME)
            return false;
        if (b == BTN_A && pointing() && hover < 0) {
            b = BTN_NONE;
            if (hit(18, 423, 110, 56))
                b = BTN_HOME;
            if (hit(156, 423, 120, 56))
                b = BTN_B;
            if (hit(310, 423, 120, 56))
                b = BTN_MINUS;
            if (hit(456, 423, 120, 56))
                b = BTN_PLUS;
        }
        if (b == BTN_HOME)
            return false;
        sel = move_grid(sel, 40, b, 10, 40);
        int n = strlen(edit);
        if (b == BTN_PLUS || (b == BTN_A && sel == 39)) {
            snprintf(buf, max_len, "%s", edit);
            return true;
        }
        if (b == BTN_MINUS || (b == BTN_A && sel == 38))
            edit[0] = 0;
        if ((b == BTN_B || (b == BTN_A && sel == 37)) && n)
            edit[n - 1] = 0;
        if (b == BTN_A && sel <= 36 && n < max_len - 1 && n < 127) {
            edit[n] = keys[sel];
            edit[n + 1] = 0;
        }
        background("Search", NULL);
        box(43, 83, 554, 47, 19, WHITE);
        label(58, 94, 20, *edit ? INK : MUTED, *edit ? edit : prompt, 516);
        for (int i = 0; i < 40; i++) {
            int x = 43 + i % 10 * 56, y = 148 + i / 10 * 55;
            char ch[2] = {i < 36 ? keys[i] : 0, 0};
            const char *cmd[] = {"Space", "Del", "Clear", "Go"};
            panel(x, y, 49, 46, 10, i == sel);
            center(x + 24, y + 12, i < 36 ? 20 : 14, i == 39 ? BLUE : INK,
                   i < 36 ? ch : cmd[i - 36], 47);
        }
        foot();
        badge(26, 439, "H", "Cancel");
        badge(176, 439, "B", "Delete");
        badge(329, 439, "-", "Clear");
        badge(475, 439, "+", "Search");
        present();
    }
}

static int list(bool online, const ws_hb_catalog_t *hb, const ws_installed_t *items, int count, int sel,
                const ws_storage_t *dev, const char *filter)
{
    sel = clamp(sel, count);
    for (;;) {
        ws_button_t b = ui_poll_button();
        int top = sel / 6 * 6, hover = -1;
        for (int i = 0; i < 6 && top + i < count; i++)
            if (hit(44, 91 + i * 53, 552, 46))
                hover = top + i;
        if (hover >= 0)
            sel = hover;
        if (b == BTN_A && pointing() && hover < 0)
            b = online && hit(445, 420, 190, 60) ? BTN_RIGHT
                : hit(0, 420, 130, 60)             ? BTN_B
                : hit(291, 420, 170, 60)         ? BTN_PLUS
                : (hb && hit(140, 420, 130, 60)) ? BTN_1
                                                 : BTN_NONE;
        if (b == BTN_HOME)
            return -1;
        if (b == BTN_B)
            return -2;
        if (hb && b == BTN_1)
            return -3;
        if (hb && b == BTN_LEFT)
            return -4;
        if (hb && b == BTN_RIGHT)
            return -5;
        if (b == BTN_A && count)
            return sel;
        sel = move_grid(sel, count, b, 1, 6);
        top = sel / 6 * 6;
        background(hb ? (*filter ? filter : "Homebrew") : "Installed", dev);
        if (!count)
            center(320, 218, 23, MUTED, "No items found", 490);
        for (int i = top; i < count && i < top + 6; i++) {
            int y = 91 + (i - top) * 53;
            panel(44, y, 552, 46, 11, i == sel);
            label(61, y + 11, 19, INK, hb ? hb->apps[i].display_name : items[i].name, 372);
            center(508, y + 13, 15, BLUE, hb ? hb->apps[i].category : items[i].platform, 132);
        }
        foot();
        badge(37, 439, "B", "Back");
        if (hb)
            badge(163, 439, "1", "Search");
        badge(306, 439, "+", online ? "More" : "Next page");
        if (online) badge(450, 439, ">", "Next page");
        else badge(491, 439, "A", "Open");
        present();
    }
}
int ui_installed_list(const ws_installed_t *items, int count, int sel, const ws_storage_t *dev)
{
    return list(false, NULL, items, count, sel, dev, "");
}
int ui_hb_list(const ws_hb_catalog_t *hb, int sel, const ws_storage_t *dev, const char *query,
               const char *filter)
{
    (void)query;
    return list(false, hb, NULL, hb->count, sel, dev, filter);
}
bool ui_hb_detail(const ws_homebrew_t *hb, const ws_storage_t *dev)
{
    char size[64];
    snprintf(size, sizeof size, "Install on %s  (%.1f MiB)", dev->name,
             hb->archive_size / 1048576.);
    const char *options[] = {size, "Cancel"};
    return menu(hb->display_name, dev, options, 2, 0, false) == 0;
}

int ui_installed_detail(const ws_installed_t *item, bool desktop)
{
    const char *options[] = {"Play", "Update cover", desktop ? "Back up save" : "Download cheats",
                             "Restore save", "Delete from drive"};
    int actions[] = {6, 1, desktop ? 4 : 2, 5, 3};
    int count = desktop ? 5 : 4;
    if (!item->id[0]) {
        if (strcmp(item->platform, "app")) {
            options[0] = "Back";
            actions[0] = 0;
        }
        count = 2;
    }
    options[count - 1] = "Delete from drive";
    actions[count - 1] = 3;
    int k = menu(item->name, NULL, options, count, 0, true);
    if (k < 0)
        return 0;
    int act = actions[k];
    if (act == 1)
        artwork_reset(item->id);
    if (act == 3) {
        const char *confirm[] = {"Cancel", "Delete entire folder"};
        if (menu(item->path, NULL, confirm, 2, 0, true) != 1)
            return 0;
    }
    return act;
}

int ui_online_list(const ws_hb_catalog_t *rows, int sel, const ws_storage_t *dev, unsigned page)
{
    char label[48];
    snprintf(label, sizeof label, "Roms Games   /   %u", page);
    return list(true, rows, NULL, rows->count, sel, dev, label);
}

bool ui_online_confirm(const char *title, const ws_storage_t *dev)
{
    const char *options[] = {"Download and install", "Cancel"};
    return menu(title, dev, options, 2, 0, false) == 0;
}
