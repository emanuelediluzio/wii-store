#include "music.h"
#include "http.h"
#include "config.h"
#include "ui.h"
#include "play.h"
#include "artwork.h"
#include "paint.h"
#include "covers.h"
#include "disc.h"
#include "avatars.h"
#include "room.h"
#include "stats.h"
#include <ogc/lwp_watchdog.h>
#include <gccore.h>
#include <math.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <strings.h>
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
    ws_button_t key = gc == BTN_NONE ? b : gc;
    if (key == BTN_A || key == BTN_PLUS)
        ui_sound(SOUND_ACCEPT);
    else if (key == BTN_B || key == BTN_MINUS)
        ui_sound(SOUND_BACK);
    else if (key != BTN_NONE)
        ui_sound(SOUND_FOCUS);
    return key;
}

static char last_msg[640];
static void draw_message(const char *text, bool wait);

ws_button_t ui_wait_button(void)
{
    ws_button_t b;
    /* Keep redrawing the last message so the pointer stays alive while we wait. */
    while ((b = ui_poll_button()) == BTN_NONE) {
        if (last_msg[0]) draw_message(last_msg, true);
        else VIDEO_WaitVSync();
    }
    last_msg[0] = 0;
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
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_msg, sizeof last_msg, fmt, ap);
    va_end(ap);
    draw_message(last_msg, false);
}

static void draw_message(const char *text, bool wait)
{
    char buf[640];
    snprintf(buf, sizeof buf, "%s", text);
    background("Status", NULL);
    panel(42, 120, 556, 220, 24, false);
    int line = 0;
    char *save = NULL;
    for (char *s = strtok_r(buf, "\n", &save); s && line < 6; s = strtok_r(NULL, "\n", &save)) {
        center(320, 173 + line * 28, line ? 16 : 21, line ? MUTED : INK, s, 524);
        line++;
    }
    if (wait) badge(491, 439, "A", "Continue");
    present();
}

int ui_progress(uint64_t done, uint64_t total, void *user)
{
    static int last = -1;
    int pct = total ? (int)(done * 100 / total) : 0;
    if (pct != last) {
        char size[72];
        snprintf(size, sizeof size, "%.1f / %.1f MiB    %d%%", done / 1048576., total / 1048576.,
                 pct);
        last = pct;
        background("Transfer", NULL);
        panel(58, 135, 524, 182, 24, false);
        center(320, 163, 26, INK, user ? (const char *)user : "Downloading", 480);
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
        if (hover >= 0 && hover != sel)
            ui_sound(SOUND_FOCUS);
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
                drives ? (i ? "USB drive" : "SD card") : (i ? "My games" : "Game library");
            char sub[80];
            if (drives) {
                if (drives[i].mounted)
                    snprintf(sub, sizeof sub, "%.2f GiB available",
                             drives[i].free_bytes / 1073741824.);
                else
                    strcpy(sub, "Not connected");
                if (drives[i].total_bytes) {
                    float used = 1.f - (float)drives[i].free_bytes / drives[i].total_bytes;
                    box(cx - 88, y + 177, 176, 7, 3, 0xd7e9f8ff);
                    if (used > .01f)
                        box(cx - 88, y + 177, 176 * used, 7, 3, used > .9f ? RED : AQUA);
                }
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
        int step = count == 6 ? 52 : count > 4 ? 58 : 62;
        int top = (count > 4 ? 254 : 240) - count * step / 2, hover = -1;
        for (int i = 0; i < count; i++)
            if (hit(94, top + i * step, 452, 50))
                hover = i;
        if (hover >= 0 && hover != selected)
            ui_sound(SOUND_FOCUS);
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

int ui_select_offline(const ws_storage_t *dev, const char **labels, int count)
{
    int k = menu("Choose a section", dev, labels, count, 0, false);
    return k == -2 ? count - 1 : k;
}

void ui_splash(const char *status, int start, int end)
{
    for (int t = start; t < end; t++) {
        background(NULL, NULL);
        box(0, 0, 640, 65, 0, 0xf2fbffff);
        float size = 70 + 30 * ease(t);
        float y = 159 - 3 * sinf(t * .10f);
        store_logo(320 - size / 2, y - size / 2, size);
        center(320, 232, 42, INK, "Wii Store", 400);
        center(320, 315, 18, MUTED, status, 500);
        for (int i = 0; i < 3; i++)
            box(297 + i * 19, 361 - 5 * sinf(.19f * t - i), 9, 9, 4, i == 1 ? BLUE : AQUA);
        present();
    }
}

void ui_loading(const char *section, const char *status, int t)
{
    background(section, NULL);
    float y = 186 - 4 * sinf(t * .10f);
    store_logo(320 - 40, y - 40, 80);
    center(320, 268, 24, INK, status, 520);
    for (int i = 0; i < 3; i++)
        box(297 + i * 19, 314 - 5 * sinf(.19f * t - i), 9, 9, 4, i == 1 ? BLUE : AQUA);
    present();
}

int ui_select_mode(const ws_storage_t *dev, bool desktop)
{
    if (desktop) {
        const char *labels[] = {"Roms Games Shop", "Shared folders", "Open Shop Channel",
                                "My games"};
        const int modes[] = {4, 0, 2, 3};
        int sel = 0;
        for (;;) {
            ws_button_t b = ui_poll_button();
            int hover = hit(47, 83, 546, 119) ? 0 : -1;
            for (int i = 1; i < 4; i++)
                if (hit(47, 151 + i * 62, 546, 55))
                    hover = i;
            if (hover >= 0 && hover != sel)
                ui_sound(SOUND_FOCUS);
            if (hover >= 0)
                sel = hover;
            if (b == BTN_UP)
                sel = (sel + 3) % 4;
            if (b == BTN_DOWN)
                sel = (sel + 1) % 4;
            if (b == BTN_HOME)
                return -1;
            if (b == BTN_B || (b == BTN_A && hit(450, 421, 180, 59)))
                return -2;
            if (b == BTN_A && (!pointing() || hover >= 0))
                return modes[sel];
            if (b == BTN_1 || (b == BTN_A && hit(134,421,152,59)))
                return 6;
            if (b == BTN_2 || (b == BTN_A && hit(286,421,164,59))) {
                const char *choices[]={"Wii Store theme","Play menu.wav from drive","Music on / off","Effects on / off","Back"};
                int choice=menu("Music and sound",dev,choices,5,0,false);
                if (choice==0) music_file(NULL);
                if (choice==1) {
                    char path[96];
                    snprintf(path,sizeof path,"%sapps/wii-store/menu.wav",dev->root);
                    if (!music_file(path)) {
                        ui_message("Use menu.wav (mono PCM, 16 kHz, 16 bit).\nMaximum 2 MiB.");
                        ui_wait_button();
                    }
                }
                if (choice==2) music_toggle();
                if (choice==3) music_effects();
            }
            background("Home", dev);
            panel(47, 83, 546, 119, 24, sel == 0);
            box(52, 88, 536, 109, 20, sel == 0 ? BLUE : 0x317bbaff);
            box(109, 107, 38, 38, 18, WHITE);
            box(115, 113, 26, 26, 13, BLUE);
            box(90, 124, 76, 54, 10, WHITE);
            box(102, 148, 21, 6, 2, BLUE);
            box(110, 140, 6, 22, 2, BLUE);
            box(135, 151, 9, 9, 4, AQUA);
            box(146, 141, 9, 9, 4, BLUE);
            label(191, 107, 33, WHITE, labels[0], 380);
            label(193, 153, 18, WHITE, "Download Wii and GameCube games", 372);
            for (int i = 1; i < 4; i++) {
                int y = 151 + i * 62;
                panel(47, y, 546, 55, 18, i == sel);
                if (i == 1)
                    folder_icon(81, y + 12, .51f);
                else {
                    box(82, y + 11, 38, 33, 9, i == 2 ? AQUA : BLUE);
                    center(101, y + 14, 21, WHITE, i == 2 ? "H" : "+", 36);
                }
                label(153, y + 15, 21, INK, labels[i], 390);
                center(553, y + 15, 21, BLUE, ">", 30);
            }
            foot();
            badge(46, 439, "A", "Open");
            badge(151,439,"1","Friends");
            badge(304,439,"2",music_enabled()?"Music":"Muted");
            badge(476, 439, "B", "Storage");
            present();
        }
    }
    const char *modes[] = {"Game library", "Remote queue", "Homebrew apps", "My games", "Friends"};
    int k = menu("Choose a section", dev, modes, 5, 0, false);
    return k == 4 ? 6 : k;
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
        if (hover >= 0 && hover != sel)
            ui_sound(SOUND_FOCUS);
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
    const char *keys = "QWERTYUIOPASDFGHJKL'ZXCVBNM-.:1234567890&!,()/ ";
    char edit[128];
    snprintf(edit, sizeof edit, "%s", buf);
    int sel = 0;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1;
        for (int i = 0; i < 50; i++)
            if (hit(43 + i % 10 * 56, 136 + i / 10 * 54, 49, 46))
                hover = i;
        if (hover >= 0 && hover != sel)
            ui_sound(SOUND_FOCUS);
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
        sel = move_grid(sel, 50, b, 10, 50);
        int n = strlen(edit);
        if (b == BTN_PLUS || (b == BTN_A && sel == 49)) {
            snprintf(buf, max_len, "%s", edit);
            return true;
        }
        if (b == BTN_MINUS || (b == BTN_A && sel == 48))
            edit[0] = 0;
        if ((b == BTN_B || (b == BTN_A && sel == 47)) && n)
            edit[n - 1] = 0;
        if (b == BTN_A && sel <= 46 && n < max_len - 1 && n < 127) {
            edit[n] = keys[sel];
            edit[n + 1] = 0;
        }
        bool search = strstr(prompt, "earch") || strstr(prompt, "itle") || strstr(prompt, "ilter");
        background(search ? "Search" : "Keyboard", NULL);
        box(43, 83, 554, 47, 19, WHITE);
        const char *tail = edit;
        while (text_width(tail, 20) > 493)
            tail++;
        label(58, 94, 20, *edit ? INK : MUTED, *edit ? tail : prompt, 510);
        if (*edit && ticks % 60 < 38)
            box(60 + text_width(tail, 20), 94, 2, 23, 1, BLUE);
        for (int i = 0; i < 50; i++) {
            int x = 43 + i % 10 * 56, y = 136 + i / 10 * 54;
            char ch[2] = {i < 46 ? keys[i] : 0, 0};
            const char *cmd[] = {"Space", "Del", "Clear", search ? "Find" : "OK"};
            panel(x, y, 49, 46, 10, i == sel);
            center(x + 24, y + 12, i < 46 ? 20 : 14, i == 49 ? BLUE : INK,
                   i < 46 ? ch : cmd[i - 46], 47);
        }
        foot();
        badge(26, 439, "H", "Cancel");
        badge(176, 439, "B", "Delete");
        badge(329, 439, "-", "Clear");
        badge(475, 439, "+", search ? "Search" : "Done");
        present();
    }
}

/* 11x11 star drawn with runs of boxes, like the avatars. */
static const char *star_px = "00000100000"
                             "00001110000"
                             "00001110000"
                             "00011111000"
                             "11111111111"
                             "01111111110"
                             "00111111100"
                             "00111111100"
                             "01111011110"
                             "01110001110"
                             "11000000011";
static void star(float x, float y, float size, bool on)
{
    float c = size / 11.f;
    for (int row = 0; row < 11; row++)
        for (int col = 0; col < 11;) {
            if (star_px[row * 11 + col] != '1') { col++; continue; }
            int run = 1;
            while (col + run < 11 && star_px[row * 11 + col + run] == '1') run++;
            box(x + col * c, y + row * c, run * c + .5f, c + .5f, 0, on ? 0xffb81cff : 0xc6d6e6ff);
            col += run;
        }
}
static void stars(float x, float y, float size, int rating)
{
    for (int i = 0; i < 5; i++) star(x + i * size * 1.25f, y, size, i < rating);
}

static int list(const char *server, const ws_hb_catalog_t *hb, const ws_installed_t *items,
                int count, int sel, const ws_storage_t *dev, const char *filter)
{
    sel = clamp(sel, count);
    for (;;) {
        ws_button_t b = ui_poll_button();
        int top = sel / 6 * 6, hover = -1;
        for (int i = 0; i < 6 && top + i < count; i++)
            if (hit(44, 91 + i * 53, 552, 46))
                hover = top + i;
        if (hover >= 0 && hover != sel)
            ui_sound(SOUND_FOCUS);
        if (hover >= 0)
            sel = hover;
        if (b == BTN_A && pointing() && hover < 0)
            b = hit(0, 420, 130, 60)             ? BTN_B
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
        background(hb ? (*filter ? filter : "Homebrew") : "My games", dev);
        if (hb) {
            char info[112];
            snprintf(info, sizeof info, "%d apps   /   Left and Right: category", count);
            label(52, 66, 15, MUTED, info, 542);
        }
        if (!hb) {
            char summary[112];
            snprintf(summary, sizeof summary, "Largest first     /     %.2f of %.2f GiB free",
                     dev->free_bytes / 1073741824., dev->total_bytes / 1073741824.);
            label(50, 66, 15, MUTED, summary, 530);
        }
        if (!count)
            center(320, 218, 23, MUTED, "No items found", 490);
        for (int i = top; i < count && i < top + 6; i++) {
            int y = 91 + (i - top) * 53;
            panel(44, y, 552, 46, 11, i == sel);
            if (hb) {
                bool own = !server || !*server;
                GXTexObj *tex = own ? app_icon(hb->apps[i].name) : artwork(server, hb->apps[i].icon);
                if (tex && own)
                    picture(tex, 52, y + 5, 96, 36, WHITE);
                else if (tex)
                    picture(tex, 52, y - 19, 61, 83, WHITE);
                label(own ? 158 : 122, y + 11, 18, INK, hb->apps[i].display_name, own ? 273 : 309);
            } else if (disc_item(&items[i])) {
                box(56, y + 8, 30, 30, 15, AQUA);
                box(67, y + 19, 8, 8, 4, WHITE);
                label(96, y + 11, 19, INK, items[i].name, 337);
            } else {
                ws_stat_t *r = stats_get(items[i].id);
                label(61, y + 11, 19, INK, items[i].name, r && r->rating ? 280 : 372);
            }
            ws_stat_t *rated = hb ? NULL : stats_get(items[i].id);
            if (rated && rated->rating) stars(436 - 5 * 14 * 1.25f, y + 16, 14, rated->rating);
            char size[48];
            if (!hb && disc_item(&items[i]))
                snprintf(size, sizeof size, "In drive");
            else if (!hb)
                snprintf(size, sizeof size, "%.1f MiB", items[i].size_bytes / 1048576.);
            center(508, y + 13, 15, BLUE, hb ? hb->apps[i].category : size, 132);
        }
        foot();
        badge(37, 439, "B", "Back");
        if (hb)
            badge(163, 439, "1", "Search");
        badge(306, 439, "+", "Next page");
        badge(491, 439, "A", "Open");
        present();
    }
}
/* My games as a 3D cover flow: boxes on a shelf, the drive's disc always first. */
static float flow_pos = -1;

static void flow_place(float f, float *x, float *z, float *yaw)
{
    float a = fabsf(f), k = f < 0 ? -1 : 1;
    if (a < 1) {
        *x = 320 + f * 160;
        *z = 80 - 120 * a;
        *yaw = -f * 68;
    } else {
        *x = 320 + k * (160 + (a - 1) * 56);
        *z = -40;
        *yaw = -k * 68;
    }
}

int ui_installed_list(const ws_installed_t *items, int count, int sel, const ws_storage_t *dev)
{
    sel = clamp(sel, count);
    if (flow_pos < 0 || flow_pos >= count) flow_pos = sel;
    covers_open(dev->root);
    unsigned opened = ticks;
    for (;;) {
        ws_button_t b = ui_poll_button();
        /* Pointer: the middle box opens, a side box comes to the middle. */
        int hover = -1;
        for (int i = 0; i < count; i++) {
            float f = i - flow_pos, x, z, yaw;
            if (fabsf(f) > 4.5f) continue;
            flow_place(f, &x, &z, &yaw);
            float w = fabsf(f) < .5f ? 170 : 60;
            if (hit(x - w / 2, 105, w, 222) && (hover < 0 || fabsf(f) < fabsf(hover - flow_pos)))
                hover = i;
        }
        if (b == BTN_HOME) return -1;
        if (b == BTN_B || (b == BTN_A && pointing() && hit(0, 420, 130, 60))) return -2;
        if (b == BTN_A && pointing() && hover >= 0 && hover != sel) {
            sel = hover;
            ui_sound(SOUND_FOCUS);
            b = BTN_NONE;
        }
        if (b == BTN_A && count && (!pointing() || hover == sel || hit(460, 420, 180, 60)))
            return sel;
        int step = b == BTN_LEFT || b == BTN_UP ? -1 : b == BTN_RIGHT || b == BTN_DOWN ? 1
                 : b == BTN_MINUS ? -5 : b == BTN_PLUS ? 5 : 0;
        if (step) {
            sel = clamp(sel + step, count);
        }
        flow_pos += (sel - flow_pos) * .18f;
        if (fabsf(sel - flow_pos) < .002f) flow_pos = sel;

        background("My games", dev);
        char summary[112];
        snprintf(summary, sizeof summary, "%d games and apps     /     %.2f of %.2f GiB free", count,
                 dev->free_bytes / 1073741824., dev->total_bytes / 1073741824.);
        label(50, 66, 15, MUTED, summary, 530);
        if (!count) {
            center(320, 200, 23, MUTED, "No games yet", 490);
            center(320, 236, 17, MUTED, "Insert a disc, or install games from the shop.", 520);
        }
        /* Farthest boxes first: no depth buffer, so draw back to front. */
        int order[64], n = 0;
        for (int i = 0; i < count && n < 64; i++)
            if (fabsf(i - flow_pos) < 5.5f) order[n++] = i;
        for (int a = 0; a < n; a++)
            for (int c = a + 1; c < n; c++)
                if (fabsf(order[c] - flow_pos) > fabsf(order[a] - flow_pos)) {
                    int t = order[a]; order[a] = order[c]; order[c] = t;
                }
        scene_begin();
        for (int k = 0; k < n; k++) {
            int i = order[k];
            const ws_installed_t *it = &items[i];
            float f = i - flow_pos, x, z, yaw;
            flow_place(f, &x, &z, &yaw);
            bool gc = !strcmp(it->platform, "gamecube") || !strcmp(it->platform, "discgc");
            bool app = !strcmp(it->platform, "app");
            float w = 133, h = 186;
            float light = 1 - fminf(fabsf(f), 4) * .1f;
            if (disc_item(it)) {
                float t = (ticks - opened) * 1.f;
                float out = fabsf(f) < .5f ? 38 + 6 * sinf(t * .05f) : 22;
                scene_disc(x, 214, z - 4, yaw, out, t * 3, w * .44f);
            }
            scene_box(it->id[0] ? box_cover(it->id) : NULL, x, 214, z, yaw, w, h, gc ? 14 : 20,
                      gc ? 0x2b2d33ff : app ? 0x9fb6cbff : 0xf4f6f8ff,
                      app ? 0xdbe9f5ff : gc ? 0x6b5fb0ff : 0x3a8fdcff, light);
        }
        scene_end();
        /* Placeholder titles on boxes without a cover yet. */
        for (int k = 0; k < n; k++) {
            int i = order[k];
            if (fabsf(i - flow_pos) > .5f || (items[i].id[0] && box_cover(items[i].id))) continue;
            center(320, 196, 17, WHITE, items[i].name, 140);
        }
        if (count) {
            const ws_installed_t *it = &items[sel];
            bool gc = !strcmp(it->platform, "gamecube") || !strcmp(it->platform, "discgc");
            center(320, 350, 23, INK, it->name, 560);
            ws_stat_t *st = it->id[0] ? stats_get(it->id) : NULL;
            char info[112];
            const char *kind = disc_item(it) ? (gc ? "GameCube disc  /  In drive" : "Wii disc  /  In drive")
                             : !strcmp(it->platform, "app") ? "Homebrew app"
                             : gc ? "GameCube" : "Wii";
            if (st && st->sessions) {
                char played[80];
                stats_summary(st, played, sizeof played);
                snprintf(info, sizeof info, "%s  /  %s", kind, played);
            } else
                snprintf(info, sizeof info, "%s", kind);
            float tw = text_width(info, 15), sw = st && st->rating ? 5 * 14 * 1.25f + 14 : 0;
            label(320 - (tw + sw) / 2, 381, 15, MUTED, info, 540);
            if (sw) stars(320 - (tw + sw) / 2 + tw + 14, 383, 14, st->rating);
            char pos[24];
            snprintf(pos, sizeof pos, "%d / %d", sel + 1, count);
            center(320, 403, 14, BLUE, pos, 120);
        }
        foot();
        badge(37, 439, "B", "Back");
        badge(236, 439, "+", "Skip 5");
        badge(491, 439, "A", "Open");
        present();
    }
}
int ui_hb_list(const ws_hb_catalog_t *hb, int sel, const ws_storage_t *dev, const char *query,
               const char *filter, const char *server)
{
    (void)query;
    return list(server, hb, NULL, hb->count, sel, dev, filter);
}
bool ui_hb_detail(const ws_homebrew_t *hb, const ws_storage_t *dev, const char *server)
{
    for (;;) {
        ws_button_t b = ui_poll_button();
        if (b == BTN_B || b == BTN_HOME || (b == BTN_A && hit(0, 421, 155, 59)))
            return false;
        if (b == BTN_A && (!pointing() || hit(145, 311, 350, 55) || hit(445, 421, 195, 59)))
            return true;
        background("Open Shop Channel", dev);
        panel(48, 100, 544, 292, 22, false);
        bool own = !server || !*server;
        GXTexObj *tex = own ? app_icon(hb->name) : artwork(server, hb->icon);
        if (tex && own)
            picture(tex, 62, 132, 152, 57, WHITE);
        else if (tex)
            picture(tex, 66, 69, 152, 207, WHITE);
        label(226, 130, 22, INK, hb->display_name, 338);
        label(226, 166, 17, BLUE, hb->author, 329);
        char info[128];
        snprintf(info, sizeof info, "%s   /   %s", hb->category, hb->version);
        label(226, 196, 16, MUTED, info, 333);
        center(320, 238, 17, INK, hb->short_desc, 502);
        snprintf(info, sizeof info, "%.1f MiB download   /   %.1f MiB free",
                 hb->archive_size / 1048576., dev->free_bytes / 1048576.);
        center(320, 270, 16, MUTED, info, 496);
        box(145, 311, 350, 55, 26, BLUE);
        center(320, 325, 20, WHITE, "Install app", 321);
        foot();
        badge(35, 439, "B", "Back");
        badge(471, 439, "A", "Install");
        present();
    }
}

/* Games Shop: your games (disc and drive) with covers, then two rows of homebrew games. */
int ui_games_shop(const ws_installed_t *mine, int nmine, const ws_hb_catalog_t *hb,
                  const int *const rows[2], const int nrow[2], const ws_storage_t *dev,
                  int *row_io, int *col_io)
{
    static const char *titles[3] = {"Your games", "New homebrew games", "Worth a try"};
    const int per[3] = {7, 4, 4};
    int count[3] = {nmine, nrow[0], nrow[1]};
    int r = *row_io, c = *col_io;
    if (r < 0 || r > 2) r = 0;
    covers_open(dev->root);
    for (;;) {
        if (!count[r]) for (int k = 0; k < 3; k++) if (count[k]) { r = k; break; }
        c = count[r] ? clamp(c, count[r]) : 0;
        ws_button_t b = ui_poll_button();
        int hr = -1, hc = -1;
        for (int k = 0; k < 3; k++) {
            int top = (k == r ? c : 0) / per[k] * per[k];
            for (int i = 0; i < per[k] && top + i < count[k]; i++) {
                bool hitbox = k == 0 ? hit(34 + i * 82, 112, 74, 104) : hit(30 + i * 148, k == 1 ? 248 : 342, 138, 70);
                if (hitbox) { hr = k; hc = top + i; }
            }
        }
        if (hr >= 0 && (hr != r || hc != c)) { ui_sound(SOUND_FOCUS); r = hr; c = hc; }
        if (b == BTN_HOME || b == BTN_B || (b == BTN_A && pointing() && hit(0, 420, 120, 60))) return -1;
        if (b == BTN_1 || (b == BTN_A && pointing() && hit(130, 420, 130, 60))) { *row_io = r; *col_io = c; return -3; }
        if (b == BTN_PLUS || (b == BTN_A && pointing() && hit(280, 420, 170, 60))) { *row_io = r; *col_io = c; return -2; }
        if (b == BTN_A && count[r] && (!pointing() || hr >= 0 || hit(460, 420, 180, 60))) {
            *row_io = r;
            *col_io = c;
            return r == 0 ? c : 1000 + rows[r - 1][c];
        }
        if (b == BTN_LEFT && c > 0) c--;
        if (b == BTN_RIGHT && c + 1 < count[r]) c++;
        if (b == BTN_UP || b == BTN_DOWN) {
            int d = b == BTN_UP ? -1 : 1;
            for (int k = r + d; k >= 0 && k <= 2; k += d)
                if (count[k]) { int pos = c % per[r]; r = k; c = clamp(pos, count[k]); break; }
        }

        background("Games Shop", dev);
        for (int k = 0; k < 3; k++) {
            float y = k == 0 ? 84 : k == 1 ? 222 : 316;
            label(36, y, 17, k == r ? BLUE : INK, titles[k], 400);
            if (k == 0 && !count[0]) {
                panel(34, 112, 572, 104, 16, false);
                center(320, 146, 17, MUTED, "Insert a disc, or copy your own discs to the drive.", 540);
                continue;
            }
            int top = (k == r ? c : 0) / per[k] * per[k];
            if (count[k] > per[k]) {
                char pg[24];
                snprintf(pg, sizeof pg, "%d / %d", (k == r ? c : 0) + 1, count[k]);
                label(540, y + 2, 14, MUTED, pg, 70);
            }
            for (int i = 0; i < per[k] && top + i < count[k]; i++) {
                int idx = top + i;
                bool on = k == r && idx == c;
                if (k == 0) {
                    const ws_installed_t *it = &mine[idx];
                    float x = 34 + i * 82, yy = 112 - (on ? 4 : 0);
                    GXTexObj *tex = it->id[0] ? box_cover(it->id) : NULL;
                    if (on) box(x - 4, yy - 4, 82, 112, 10, AQUA);
                    if (tex) picture(tex, x, yy, 74, 104, WHITE);
                    else {
                        panel(x, yy, 74, 104, 10, on);
                        center(x + 37, yy + 40, 12, INK, it->name, 70);
                    }
                    if (disc_item(it)) {
                        box(x + 4, yy + 84, 66, 16, 8, BLUE);
                        center(x + 37, yy + 85, 11, WHITE, "In drive", 64);
                    }
                } else {
                    const ws_homebrew_t *a = &hb->apps[rows[k - 1][idx]];
                    float x = 30 + i * 148, yy = (k == 1 ? 248 : 342) - (on ? 3 : 0);
                    panel(x, yy, 138, 70, 14, on);
                    GXTexObj *tex = app_icon(a->name);
                    if (tex) picture(tex, x + 21, yy + 6, 96, 36, WHITE);
                    center(x + 69, yy + 46, 13, INK, a->display_name, 130);
                }
            }
        }
        /* What is selected, in one line under the header. */
        char info[140] = "";
        if (count[r]) {
            if (r == 0) {
                const ws_installed_t *it = &mine[c];
                snprintf(info, sizeof info, "%s   /   %s", it->name,
                         disc_item(it) ? "in the drive" : !strcmp(it->platform, "gamecube") ? "GameCube" : "Wii");
            } else {
                const ws_homebrew_t *a = &hb->apps[rows[r - 1][c]];
                snprintf(info, sizeof info, "%s   /   %s   /   %.1f MiB", a->display_name, a->author,
                         a->archive_size / 1048576.);
            }
        }
        label(50, 62, 14, MUTED, info, 540);
        foot();
        badge(22, 439, "B", "Back");
        badge(140, 439, "1", "Search");
        badge(290, 439, "+", "All games");
        badge(491, 439, "A", r == 0 ? "Play" : "Get");
        present();
    }
}

static int ui_rate(const char *title, int current)
{
    int sel = current > 0 ? current : 3;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1;
        for (int i = 0; i < 5; i++)
            if (hit(110 + i * 88, 190, 76, 76)) hover = i + 1;
        if (hover > 0 && hover != sel) ui_sound(SOUND_FOCUS);
        if (hover > 0) sel = hover;
        if (b == BTN_RIGHT && sel < 5) sel++;
        if (b == BTN_LEFT && sel > 1) sel--;
        if (b == BTN_MINUS) return 0;
        if (b == BTN_A && (!pointing() || hover > 0)) return sel;
        if (b == BTN_B || b == BTN_HOME || (b == BTN_A && hit(460, 423, 160, 57))) return -1;
        background("Rate", NULL);
        center(320, 92, 23, INK, title, 540);
        center(320, 132, 17, MUTED, "How much did you like it?", 500);
        for (int i = 0; i < 5; i++) {
            panel(110 + i * 88, 190, 76, 76, 18, i + 1 == sel);
            star(121 + i * 88, 201, 54, i < sel);
        }
        const char *words[] = {"", "Not for me", "It was OK", "Good", "Great", "A favorite"};
        center(320, 296, 21, BLUE, words[sel], 400);
        center(320, 336, 15, MUTED, "Your ratings pick games for you in the shop.", 560);
        foot();
        badge(43, 439, "A", "Save");
        badge(250, 439, "-", "Remove");
        badge(513, 439, "B", "Back");
        present();
    }
}

/* Game page in My games: cover, rating and play history, then Play. */
int ui_game_page(const ws_installed_t *item, bool disc)
{
    unsigned start = ticks;
    bool gc = !strcmp(item->platform, "gamecube") || !strcmp(item->platform, "discgc");
    const char *plat = gc ? "gamecube" : "wii";
    for (;;) {
        ws_stat_t *st = stats_get(item->id);
        int rating = st ? st->rating : 0;
        ws_button_t b = ui_poll_button();
        bool on_play = hit(284, 300, 268, 52), on_rate = hit(284, 236, 268, 44);
        if (b == BTN_B || b == BTN_HOME || (b == BTN_A && hit(0, 421, 150, 59))) return 0;
        if (b == BTN_A && (on_play || hit(470, 421, 170, 59) || !pointing())) return 6;
        if (b == BTN_1 || (b == BTN_A && (on_rate || hit(150, 421, 150, 59)))) {
            int r = ui_rate(item->name, rating);
            if (r >= 0) stats_rate(item->id, item->name, plat, r);
            continue;
        }
        if (b == BTN_2 || (b == BTN_A && hit(300, 421, 170, 59))) return 10;
        background(disc ? "Disc in drive" : "My games", NULL);
        panel(46, 92, 548, 301, 25, false);
        GXTexObj *tex = artwork(NULL, item->id);
        float h = 240 + 18 * ease(ticks - start), w = h * 176 / 240;
        if (tex)
            picture(tex, 163 - w / 2, 242 - h / 2, w, h, WHITE);
        else {
            box(163 - w * .43f, 242 - h / 2 + 7, w * .86f, h - 14, 8, 0xcde6f8ff);
            center(163, 200, 21, BLUE, gc ? "GameCube" : "Wii", w * .8f);
            center(163, 236, 17, INK, item->id, w * .8f);
        }
        label(284, 112, 16, BLUE, disc ? (gc ? "GAMECUBE DISC" : "WII DISC") : gc ? "GAMECUBE" : "WII", 280);
        game_title(item->name);
        char line[120];
        stats_summary(st, line, sizeof line);
        label(284, 212, 15, MUTED, line, 300);
        panel(284, 236, 268, 44, 14, on_rate);
        if (rating)
            stars(300, 248, 20, rating);
        else
            label(300, 247, 17, BLUE, "Rate this game", 230);
        box(284, 300, 268, 52, 26, on_play ? 0x008adfff : BLUE);
        center(418, 313, 21, WHITE, "Play", 240);
        foot();
        badge(36, 439, "B", "Back");
        badge(170, 439, "1", "Rate");
        badge(318, 439, "2", "More");
        badge(492, 439, "A", "Play");
        present();
    }
}

int ui_installed_detail(const ws_installed_t *item, bool desktop)
{
    const char *options[6] = {"Play", "Update cover", desktop ? "Back up save" : "Download cheats",
                              "Restore save", "Delete from drive"};
    int actions[6] = {6, 1, desktop ? 4 : 2, 5, 3};
    int count = desktop ? 5 : 4;
    if (!item->id[0]) {
        if (!strcmp(item->platform, "app")) {
            char path[280];
            snprintf(path, sizeof path, "%s/boot.dol", item->path);
            if (access(path, F_OK) != 0) {
                options[0] = "Back (open ELF in Homebrew Channel)";
                actions[0] = 0;
            }
        } else {
            options[0] = "Back";
            actions[0] = 0;
        }
        count = 2;
    }
    options[count - 1] = "Delete from drive";
    actions[count - 1] = 3;
    if (item->id[0]) {
        options[count] = options[count - 1];
        actions[count] = 3;
        options[count - 1] =
            !strcmp(item->platform, "wii") ? "Online & USB Loader GX" : "Open USB Loader GX";
        actions[count - 1] = 7;
        count++;
    }
    if (desktop && item->id[0]) {
        options[2] = "Games & save backups";
        actions[2] = 8;
        for (int i = 3; i < count - 1; i++) {
            options[i] = options[i + 1];
            actions[i] = actions[i + 1];
        }
        count--;
    }
    int k = menu(item->name, NULL, options, count, 0, true);
    if (k < 0)
        return 0;
    int act = actions[k];
    if (act == 8) {
        const char *opts[] = {"Copy game to computer", "Back up save", "Restore save", "Back"};
        int pick = menu("Games & saves", NULL, opts, 4, 0, false);
        return pick == 0 ? 8 : pick == 1 ? 4 : pick == 2 ? 5 : 0;
    }
    if (act == 7) {
        if (strcmp(item->platform, "wii"))
            return 7;
        const char *opts[] = {"Play with GX profile", "Use Wiimmfi for this game",
                              "Use GX default server", "Open USB Loader GX", "Back"};
        char title[100];
        gx_profile(item->id, title, sizeof title);
        int selected = menu(title, NULL, opts, 5, 0, false);
        if (selected == 1 || selected == 2) {
            const char *confirm[] = {"Cancel", "Save this game's GX profile"};
            if (menu(selected == 1 ? "Use Wiimmfi for this game?" : "Use the global GX setting?",
                     NULL, confirm, 2, 0, false) != 1)
                return 0;
            if (!gx_set_server(item->id, selected == 1 ? 2 : -1)) {
                ui_message("Could not save GX settings.\nCheck your GX installation and SD/USB.");
                ui_wait_button();
                return 0;
            }
            gx_profile(item->id, title, sizeof title);
            const char *next[] = {"Play now", "Back"};
            return menu(title, NULL, next, 2, 0, false) == 0 ? 6 : 0;
        }
        return selected == 0 ? 6 : selected == 3 ? 7 : 0;
    }
    if (act == 1)
        artwork_reset(item->id);
    if (act == 3) {
        char detail[96];
        snprintf(detail, sizeof detail, "Delete folder (%.1f MiB)", item->size_bytes / 1048576.);
        const char *confirm[] = {"Cancel", detail};
        if (menu(item->path, NULL, confirm, 2, 0, true) != 1)
            return 0;
    }
    return act;
}

const char *ws_genres[] = {"All genres", "Action", "Adventure", "Fighting",     "Misc",
                           "Platform",   "Puzzle", "Racing",    "Role-Playing", "Shooter",
                           "Simulation", "Sports", "Strategy"};
const char *ws_sorts[] = {"Popular", "A to Z", "Newest", "Oldest"};

static void filter_value(const ws_filters_t *f, int row, char *out, size_t n)
{
    if (!row && f->initial)
        snprintf(out, n, "%c", " #ABCDEFGHIJKLMNOPQRSTUVWXYZ"[f->initial]);
    else if (row == 2 && f->year)
        snprintf(out, n, "%d", f->year);
    else
        snprintf(out, n, "%s",
                 row == 0   ? "Any letter"
                 : row == 1 ? ws_genres[f->genre]
                 : row == 2 ? "Any year"
                            : ws_sorts[f->sort]);
}

bool ui_filters(ws_filters_t *filters, const ws_storage_t *dev)
{
    ws_filters_t f = *filters;
    /* Value rows 0-3 as before, 4 = Reset, 5 = Apply, 6 = Console (drawn first). */
    const char *names[] = {"Starts with", "Genre", "Release year", "Sort by"};
    static const int rows[5] = {6, 0, 1, 2, 3};
    static const int down[7] = {1, 2, 3, 4, 6, 6, 0}, up[7] = {6, 0, 1, 2, 3, 3, 4};
    int sel = 6;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1, dir = 1;
        int first = f.gc ? 2001 : 2006, last = f.gc ? 2008 : 2020;
        for (int i = 0; i < 5; i++)
            if (hit(70, 96 + 48 * i, 500, 42)) {
                hover = rows[i];
                if (hit(70, 96 + 48 * i, 210, 42))
                    dir = -1;
            }
        if (hit(70, 346, 180, 48))
            hover = 4;
        if (hit(264, 346, 306, 48))
            hover = 5;
        if (hover >= 0 && hover != sel)
            ui_sound(SOUND_FOCUS);
        if (hover >= 0)
            sel = hover;
        if (b == BTN_A && pointing() && hover < 0)
            b = hit(0, 421, 140, 59) ? BTN_B : hit(445, 421, 195, 59) ? BTN_PLUS : BTN_NONE;
        if (b == BTN_B || b == BTN_HOME)
            return false;
        if (b == BTN_PLUS || (b == BTN_A && sel == 5)) {
            *filters = f;
            return true;
        }
        if (b == BTN_UP)
            sel = up[sel];
        else if (b == BTN_DOWN)
            sel = down[sel];
        if ((sel == 4 || sel == 5) && (b == BTN_LEFT || b == BTN_RIGHT))
            sel = 9 - sel;
        if (b == BTN_A && sel == 4)
            f = (ws_filters_t){.gc = f.gc};
        if ((sel < 4 || sel == 6) && (b == BTN_LEFT || b == BTN_RIGHT || b == BTN_A)) {
            if (b != BTN_A)
                dir = b == BTN_LEFT ? -1 : 1;
            if (sel == 6) {
                f.gc = !f.gc;
                f.year = 0;
            }
            if (sel == 0)
                f.initial = (f.initial + 28 + dir) % 28;
            if (sel == 1)
                f.genre = (f.genre + 13 + dir) % 13;
            if (sel == 2) {
                if (!f.year)
                    f.year = dir > 0 ? first : last;
                else {
                    f.year += dir;
                    if (f.year < first || f.year > last)
                        f.year = 0;
                }
            }
            if (sel == 3)
                f.sort = (f.sort + 4 + dir) % 4;
        }
        background("Filters", dev);
        center(320, 70, 17, MUTED, "Use Left / Right or point at the arrows", 540);
        for (int i = 0; i < 5; i++) {
            int y = 96 + 48 * i, row = rows[i];
            char value[36];
            if (row == 6)
                snprintf(value, sizeof value, "%s", f.gc ? "GameCube" : "Wii");
            else
                filter_value(&f, row, value, sizeof value);
            panel(70, y, 500, 42, 14, row == sel);
            label(89, y + 10, 18, INK, row == 6 ? "Console" : names[row], 155);
            label(252, y + 8, 21, BLUE, "<", 30);
            center(399, y + 9, 19, BLUE, value, 220);
            label(535, y + 8, 21, BLUE, ">", 30);
        }
        panel(70, 346, 180, 48, 16, sel == 4);
        center(160, 359, 18, INK, "Reset all", 160);
        panel(264, 346, 306, 48, 16, sel == 5);
        center(417, 359, 18, BLUE, "Apply filters", 270);
        foot();
        badge(36, 439, "B", "Cancel");
        badge(463, 439, "+", "Apply");
        present();
    }
}

static void online_cover(const ws_homebrew_t *g, const char *server, float x, float y, float h)
{
    GXTexObj *tex = artwork(server, g->name);
    float w = h * 176 / 240;
    if (tex)
        picture(tex, x - w / 2, y, w, h, WHITE);
    else {
        box(x - w * .43f, y + 7, w * .86f, h - 14, 6, 0xcde6f8ff);
        center(x, y + h * .32f, 17, BLUE, strcmp(g->platform, "gamecube") ? "Wii" : "GameCube",
               w * .8f);
        center(x, y + h * .55f, 13, INK, g->display_name, w * .76f);
    }
}
/* Shop home: two labelled rows of up to five covers. */
static int online_home(const ws_hb_catalog_t *rows, int sel, const ws_storage_t *dev, const char *server,
                       const ws_filters_t *f)
{
    enum { TILE_H = 100 };
    int c0 = rows->row_count[0], c1 = rows->row_count[1], count = rows->count;
    if (c0 <= 0 || c0 > 5) c0 = count < 5 ? count : 5;
    if (c1 < 0 || c0 + c1 > count) c1 = count - c0;
    if (c1 > 5) c1 = 5;
    count = c0 + c1;
    sel = clamp(sel, count);
    const int row_y[2] = {124, 262};
    unsigned start = ticks, change = ticks;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1, prev = sel;
        for (int i = 0; i < count; i++) {
            int r = i >= c0, col = r ? i - c0 : i;
            if (hit(42 + col * 112, row_y[r] - 4, 106, TILE_H + 8)) hover = i;
        }
        if (hover >= 0 && hover != sel) ui_sound(SOUND_FOCUS);
        if (hover >= 0) sel = hover;
        if (b == BTN_A && pointing() && hover < 0 && hit(30, 66, 160, 30)) return -7;
        if (b == BTN_A && pointing() && hover < 0)
            b = hit(0, 421, 130, 59)     ? BTN_B
              : hit(130, 421, 133, 59) ? BTN_1
              : hit(263, 421, 170, 59) ? BTN_PLUS
              : hit(433, 421, 207, 59) ? BTN_A
                                       : BTN_NONE;
        if (b == BTN_HOME || b == BTN_B) return -2;
        if (b == BTN_1) return -3;
        if (b == BTN_2) return -6;
        if (b == BTN_PLUS || b == BTN_MINUS) return -5;
        if (b == BTN_A && count) return sel;
        int r = sel >= c0, col = r ? sel - c0 : sel;
        if (b == BTN_RIGHT && sel + 1 < (r ? count : c0)) sel++;
        if (b == BTN_LEFT && col > 0) sel--;
        if (b == BTN_DOWN && !r && c1) sel = c0 + (col < c1 ? col : c1 - 1);
        if (b == BTN_UP && r) sel = col < c0 ? col : c0 - 1;
        if (prev != sel) change = ticks;
        background("Roms Games Shop", dev);
        box(34, 68, 152, 26, 13, hit(30, 66, 160, 30) ? 0x008adfff : BLUE);
        center(110, 72, 15, WHITE, f->gc ? "Show Wii" : "Show GameCube", 144);
        char note[96];
        snprintf(note, sizeof note, "Home   /   %d %s games   /   +: browse all", rows->total,
                 f->gc ? "GameCube" : "Wii");
        label(196, 73, 15, BLUE, note, 400);
        for (int rr = 0; rr < 2; rr++) {
            if (rr == 1 && !c1) break;
            label(46, row_y[rr] - 25, 17, INK, rr < rows->cat_count ? rows->categories[rr] : "", 400);
        }
        if (!count) center(320, 204, 22, MUTED, "Loading suggestions...", 510);
        for (int i = 0; i < count; i++) {
            int rr = i >= c0, cc = rr ? i - c0 : i;
            float lift = sel == i ? ease(ticks - change) : 0;
            float x = 95 + cc * 112, y = row_y[rr] - 4 * lift + 5 * (1 - ease((int)(ticks - start) - i));
            float h = TILE_H + 8 * lift, w = 84 + 6 * lift;
            panel(x - w / 2, y, w, h, 11, i == sel);
            online_cover(&rows->apps[i], server, x, y - 2, h + 4);
        }
        if (count) {
            const ws_homebrew_t *g = &rows->apps[sel];
            char meta[120];
            snprintf(meta, sizeof meta, "%s   /   %s   /   %s", g->year, g->category, g->author);
            box(40, 372, 560, 46, 15, 0xffffffed);
            center(320, 374, 18, INK, g->display_name, 536);
            center(320, 396, 14, BLUE, meta, 535);
        }
        foot();
        badge(35, 439, "B", "Back");
        badge(151, 439, "1", "Search");
        badge(285, 439, "+", "All games");
        badge(471, 439, "A", "Details");
        present();
    }
}
int ui_online_list(const ws_hb_catalog_t *rows, int sel, const ws_storage_t *dev, int page,
                   const char *server, const ws_filters_t *f)
{
    // Leave room for the selected cover to lift without touching the console switch.
    enum { BAR_Y = 68, GRID_Y = 111, ROW_STEP = 127, TILE_H = 113 };
    if (f->home && rows->home) return online_home(rows, sel, dev, server, f);
    int count = rows->count;
    sel = clamp(sel, count);
    char summary[160], page_label[48];
    snprintf(summary, sizeof summary, "%s  /  %d games%s  /  %s", f->gc ? "GameCube" : "Wii",
             rows->total, rows->partial ? " (partial)" : "", ws_sorts[f->sort]);
    for (int i = 0; i < 3; i++) {
        if (!(i == 0 ? f->initial : i == 1 ? f->genre : f->year))
            continue;
        char value[36];
        filter_value(f, i, value, sizeof value);
        snprintf(summary + strlen(summary), sizeof summary - strlen(summary), "  /  %s", value);
    }
    if (f->query[0])
        snprintf(summary + strlen(summary), sizeof summary - strlen(summary), "  /  %s", f->query);
    snprintf(page_label, sizeof page_label, "%d / %d", page, rows->pages);
    unsigned start = ticks, change = ticks;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1, prev = sel;
        for (int i = 0; i < count; i++)
            if (hit(42 + i % 5 * 112, GRID_Y - 4 + i / 5 * ROW_STEP, 106, TILE_H + 8))
                hover = i;
        if (hover >= 0 && hover != sel)
            ui_sound(SOUND_FOCUS);
        if (hover >= 0)
            sel = hover;
        if (b == BTN_A && pointing() && hover < 0 && hit(30, BAR_Y - 2, 160, 30))
            return -7;
        if (b == BTN_A && pointing() && hover < 0) {
            b = hit(0, 180, 40, 120)     ? BTN_MINUS
                : hit(600, 180, 40, 120) ? BTN_PLUS
                : hit(0, 421, 130, 59)   ? BTN_B
                : hit(130, 421, 133, 59) ? BTN_1
                : hit(263, 421, 170, 59) ? BTN_2
                : hit(433, 421, 207, 59) ? BTN_A
                                         : BTN_NONE;
        }
        if (b == BTN_HOME || b == BTN_B)
            return -2;
        if (b == BTN_1)
            return -3;
        if (b == BTN_2)
            return -6;
        if (b == BTN_MINUS && page > 1)
            return -4;
        if (b == BTN_MINUS && page == 1 && !f->query[0] && !f->initial && !f->genre && !f->year)
            return -8;
        if (b == BTN_PLUS && page < rows->pages)
            return -5;
        if (b == BTN_A && count)
            return sel;
        sel = move_grid(sel, count, b, 5, 10);
        if (prev != sel)
            change = ticks;
        background("Roms Games Shop", dev);
        box(34, BAR_Y, 152, 26, 13, hit(30, BAR_Y - 2, 160, 30) ? 0x008adfff : BLUE);
        center(110, BAR_Y + 4, 15, WHITE, f->gc ? "Show Wii" : "Show GameCube", 144);
        label(196, BAR_Y + 5, 15, BLUE, summary, 290);
        center(546, BAR_Y + 5, 15, MUTED, page_label, 112);
        page_arrow(-1, page > 1);
        page_arrow(1, page < rows->pages);
        if (!count) {
            center(320, 204, 24, INK, "No matching titles", 510);
            center(320, 244, 17, MUTED, "Change your search or reset the filters", 530);
        }
        for (int i = 0; i < count; i++) {
            float lift = sel == i ? ease(ticks - change) : 0;
            float x = 95 + i % 5 * 112, y = GRID_Y + i / 5 * ROW_STEP - 4 * lift +
                                            5 * (1 - ease((int)(ticks - start) - i));
            float h = TILE_H + 8 * lift, w = 94 + 6 * lift;
            panel(x - w / 2, y, w, h, 11, i == sel);
            online_cover(&rows->apps[i], server, x, y - 2, h + 4);
        }
        if (count) {
            const ws_homebrew_t *g = &rows->apps[sel];
            char meta[120];
            snprintf(meta, sizeof meta, "%s   /   %s   /   %s", g->year, g->category, g->author);
            box(40, 364, 560, 51, 15, 0xffffffed);
            center(320, 367, 19, INK, g->display_name, 536);
            center(320, 391, 15, BLUE, meta, 535);
        }
        foot();
        badge(35, 439, "B", "Back");
        badge(151, 439, "1", "Search");
        badge(285, 439, "2", "Filters");
        badge(471, 439, "A", "Details");
        present();
    }
}
bool ui_online_confirm(const ws_homebrew_t *g, const ws_storage_t *dev, const char *server)
{
    unsigned start = ticks;
    for (;;) {
        ws_button_t b = ui_poll_button();
        if (b == BTN_B || b == BTN_HOME || (b == BTN_A && hit(0, 421, 160, 59)))
            return false;
        if (b == BTN_A && (!pointing() || hit(284, 312, 268, 52) || hit(445, 421, 195, 59)))
            return true;
        background("Game details", dev);
        panel(46, 92, 548, 301, 25, false);
        float h = 254 + 18 * ease(ticks - start);
        online_cover(g, server, 163, 242 - h / 2, h);
        char info[112];
        snprintf(info, sizeof info, "%s    /    %s    /    %s",
                 strcmp(g->platform, "gamecube") ? "WII" : "GAMECUBE", g->year, g->category);
        label(284, 119, 17, BLUE, info, 282);
        game_title(g->display_name);
        label(284, 219, 17, INK, g->author, 280);
        snprintf(info, sizeof info, "%.2f GiB free on %s", dev->free_bytes / 1073741824.,
                 dev->id == DEV_SD ? "SD" : "USB");
        label(284, 251, 16, BLUE, info, 282);
        label(284, 276, 14, MUTED, "Review space after conversion", 283);
        box(284, 312, 268, 52, 26, hit(284, 312, 268, 52) ? 0x008adfff : BLUE);
        center(418, 325, 20, WHITE, "Prepare download", 245);
        foot();
        badge(36, 439, "B", "Back");
        badge(462, 439, "A", "Prepare");
        present();
    }
}

bool ui_space(const ws_storage_t *dev, uint64_t total, uint64_t need, uint64_t margin)
{
    bool fits = !need || need + margin <= dev->free_bytes;
    char left[112], right[112], msg[144], subtitle[144];
    snprintf(left, sizeof left, "%.1f MiB free", dev->free_bytes / 1048576.);
    snprintf(right, sizeof right, "%.1f MiB to write", need / 1048576.);
    snprintf(subtitle, sizeof subtitle, "%s   /   %.1f MiB total   /   %.1f MiB already on drive",
             dev->id == DEV_SD ? "SD" : "USB", total / 1048576., (total - need) / 1048576.);
    if (fits)
        snprintf(msg, sizeof msg, "%.1f MiB left after install",
                 (dev->free_bytes - need) / 1048576.);
    else
        snprintf(msg, sizeof msg, "Free up %.1f MiB in Manage installed",
                 (need + margin - dev->free_bytes) / 1048576. + .05);
    for (;;) {
        ws_button_t b = ui_poll_button();
        if (b == BTN_HOME || b == BTN_B || (b == BTN_A && hit(0, 421, 160, 59)))
            return false;
        if (b == BTN_A && (!pointing() || hit(155, 319, 330, 54) || hit(442, 421, 198, 59)))
            return fits;
        background("Storage check", dev);
        panel(48, 100, 544, 292, 22, false);
        center(320, 125, 22, INK, subtitle, 512);
        label(86, 186, 16, MUTED, left, 214);
        center(460, 186, 16, BLUE, right, 211);
        box(86, 218, 468, 14, 7, 0xd7e9f8ff);
        float fill = dev->free_bytes ? fminf(1, (float)need / dev->free_bytes) : 1;
        if (fill > .01f)
            box(86, 218, 468 * fill, 14, 7, fits ? AQUA : RED);
        center(320, 251, 20, fits ? INK : RED, msg, 516);
        center(320, 283, 15, MUTED, "64 MiB reserved for free space", 478);
        box(155, 319, 330, 54, 24, BLUE);
        center(320, 334, 19, WHITE, fits ? "Confirm installation" : "Back", 310);
        foot();
        badge(35, 439, "B", "Cancel");
        badge(471, 439, "A", fits ? "Install" : "Back");
        present();
    }
}

bool confirm_remove_copy(const ws_installed_t *item)
{
    char label[96];
    snprintf(label, sizeof label, "Remove game only (%.1f MiB)", item->size_bytes / 1048576.);
    const char *opts[] = {"Keep local copy", label};
    return menu("Game verified on computer. Saves stay here.", NULL, opts, 2, 0, true) == 1;
}

/* The room lives on the paired desktop. Never put the per-device ID on screen. */
/* Preset pixel avatars (avatars.h) or a 12x12 / 16x16 grayscale photo in hex. */
static void portrait(int x, int y, int size, const char *pic)
{
    int len = strlen(pic);
    for (int k = 0; k < AVATAR_COUNT; k++) {
        if (strcmp(pic, avatar_names[k]))
            continue;
        float c = size / 16.f;
        const char *px = avatar_pixels[k];
        for (int row = 0; row < 16; row++)
            for (int col = 0; col < 16;) {
                int run = 1, v = px[row * 16 + col] - '0';
                while (col + run < 16 && px[row * 16 + col + run] - '0' == v) run++;
                box(x + col * c, y + row * c, run * c + .5f, c + .5f, 0, avatar_palette[k][v]);
                col += run;
            }
        return;
    }
    if ((len == 144 || len == 256) && (int)strspn(pic, "0123456789abcdef") == len) {
        int side = len == 256 ? 16 : 12;
        float c = (float)size / side;
        for (int i = 0; i < len; i++) {
            unsigned v = pic[i] <= '9' ? pic[i] - '0' : pic[i] - 'a' + 10;
            box(x + i % side * c, y + i / side * c, c + .5f, c + .5f, 0,
                (v * 14 << 24) | ((40 + v * 13) << 16) | ((90 + v * 10) << 8) | 255);
        }
        return;
    }
    box(x, y, size, size, size / 2, BLUE);
}

static int pick_avatar(const ws_storage_t *dev, int current)
{
    int sel = current;
    for (;;) {
        ws_button_t b = ui_poll_button();
        int hover = -1;
        for (int i = 0; i < AVATAR_COUNT; i++)
            if (hit(86 + i % 3 * 166, 110 + i / 3 * 150, 136, 136)) hover = i;
        if (hover >= 0 && hover != sel) ui_sound(SOUND_FOCUS);
        if (hover >= 0) sel = hover;
        if (b == BTN_RIGHT) sel = (sel + 1) % AVATAR_COUNT;
        if (b == BTN_LEFT) sel = (sel + AVATAR_COUNT - 1) % AVATAR_COUNT;
        if (b == BTN_DOWN || b == BTN_UP) sel = (sel + 3) % AVATAR_COUNT;
        if (b == BTN_A && (!pointing() || hover >= 0)) return sel;
        if (b == BTN_B || b == BTN_HOME || (b == BTN_A && hit(460, 423, 160, 57))) return current;
        background("Picture", dev);
        for (int i = 0; i < AVATAR_COUNT; i++) {
            int x = 86 + i % 3 * 166, y = 110 + i / 3 * 150;
            panel(x, y, 136, 136, 22, i == sel);
            portrait(x + 20, y + 14, 96, avatar_names[i]);
        }
        center(320, 72, 18, MUTED, "Choose how friends see you", 500);
        foot();
        badge(43, 439, "A", "Choose");
        badge(513, 439, "B", "Back");
        present();
    }
}

#define MAX_PEOPLE 24
#define MAX_LINES 150
typedef struct { char *nick, *icon, *bio; bool online, favorite; } person_t;
typedef struct { char *from, *to, *text; bool invite, play; } line_t;
static char seen_peer[MAX_PEOPLE + 1][17];
static int seen_count[MAX_PEOPLE + 1], seen_used;

static int *seen_slot(const char *peer)
{
    for (int i = 0; i < seen_used; i++)
        if (!strcasecmp(seen_peer[i], peer)) return &seen_count[i];
    if (seen_used > MAX_PEOPLE) return &seen_count[MAX_PEOPLE];
    snprintf(seen_peer[seen_used], 17, "%s", peer);
    seen_count[seen_used] = 0;
    return &seen_count[seen_used++];
}

/* "" for the room, otherwise the other person in a private conversation. */
static const char *peer_of(const line_t *l, const char *me)
{
    if (!*l->to) return "";
    return strcasecmp(l->from, me) ? l->from : l->to;
}

/* Profile kept on the SD card so the Wii remembers who you are. */
static char my_nick[17], my_bio[41], my_id[33], my_join[40], room_url[200], my_code[20];
/* Friends everywhere: the Wii Store friends service (Cloudflare, plain HTTP for the Wii). */
#define FRIENDS_URL "http://wiistore-friends.emanuelediluzio0.workers.dev/v1/friends"
static bool room_global;
static int my_avatar;
static bool profile_loaded, room_local_host;
static const char *profile_path(void)
{
    return access("sd:/apps/wii-store", F_OK) == 0 ? "sd:/apps/wii-store/profile.txt"
                                                     : "usb:/apps/wii-store/profile.txt";
}
static void profile_load(const ws_config_t *cfg)
{
    if (profile_loaded) return;
    profile_loaded = true;
    FILE *f = fopen(profile_path(), "r");
    if (f) {
        char line[64];
        char *dst[] = {my_id, my_nick, NULL, my_bio, my_join};
        int sizes[] = {33, 17, 0, 41, 40};
        for (int i = 0; i < 5 && fgets(line, sizeof line, f); i++) {
            line[strcspn(line, "\r\n")] = 0;
            if (i == 2) {
                for (int k = 0; k < AVATAR_COUNT; k++)
                    if (!strcmp(line, avatar_names[k])) my_avatar = k;
            } else
                snprintf(dst[i], sizes[i], "%s", line);
        }
        fclose(f);
    }
    if (strlen(my_id) != 32 || strspn(my_id, "0123456789abcdef") != 32) {
        if (cfg->chat_id[0])
            snprintf(my_id, sizeof my_id, "%s", cfg->chat_id);
        else {
            u64 t = gettime();
            for (int i = 0; i < 32; i++) {
                t = t * 6364136223846793005ULL + 1442695040888963407ULL;
                my_id[i] = "0123456789abcdef"[(t >> 59) & 15];
            }
            my_id[32] = 0;
        }
    }
}
static void profile_save(void)
{
    FILE *f = fopen(profile_path(), "w");
    if (!f) return;
    fprintf(f, "%s\n%s\n%s\n%s\n%s\n", my_id, my_nick, avatar_names[my_avatar], my_bio, my_join);
    fclose(f);
}
static int room_post(const char *body, http_response_t *res)
{
    memset(res, 0, sizeof *res);
    if (!room_local_host) return http_post(room_url, body, res);
    char *out = NULL;
    res->status = room_local(body, &out);
    res->body = out;
    res->body_len = out ? strlen(out) : 0;
    return 0;
}

/* Tells the room you are in (or the paired computer's room) which game you started. */
void ui_friends_announce(const ws_config_t *cfg, const char *title)
{
    profile_load(cfg);
    if (!my_nick[0] || !title || !*title) return;
    if (!room_url[0] && !room_local_host) {
        if (!cfg->server[0] || !cfg->chat_id[0]) return;
        snprintf(room_url, sizeof room_url, "%s/api/v1/friends", cfg->server);
    }
    char clean[97];
    int j = 0;
    for (const char *p = title; *p && j < 96; p++) {
        if (p[0] == ' ' && p[1] == '[') break;
        if (*p >= 32 && *p < 127 && *p != '|') clean[j++] = *p;
    }
    while (j && clean[j - 1] == ' ') j--;
    clean[j] = 0;
    if (!j || *clean == '@') return;
    char body[640];
    snprintf(body, sizeof body, "%s|%s|%s|%s|play|%s", my_id, my_nick, avatar_names[my_avatar], my_bio,
             clean);
    http_response_t res;
    room_post(body, &res);
    http_response_free(&res);
}

/* "192.168.1.20 4821" or "192.168.1.20:4821" -> room URL. */
static bool join_url(const char *text, char *url, int n)
{
    unsigned a, b, c, d;
    char sep, code[9] = "";
    if (sscanf(text, "%u.%u.%u.%u%c%8s", &a, &b, &c, &d, &sep, code) != 6 || a > 255 || b > 255 ||
        c > 255 || d > 255 || (sep != ' ' && sep != ':' && sep != '/') || !*code ||
        strspn(code, "0123456789") != strlen(code))
        return false;
    snprintf(url, n, "http://%u.%u.%u.%u:8090/%024d%08d/api/v1/friends", a, b, c, d, 0, atoi(code));
    return true;
}

static bool choose_room(const ws_config_t *cfg, const ws_storage_t *dev)
{
    const char *opts[4];
    int acts[4], n = 0;
    opts[n] = "Friends everywhere (friend code)"; acts[n++] = 4;
    if (cfg->server[0] && cfg->chat_id[0]) { opts[n] = "Room on my computer"; acts[n++] = 0; }
    opts[n] = room_hosting() ? "My room on this Wii" : "Host a room on this Wii"; acts[n++] = 1;
    opts[n] = "Join a friend's room"; acts[n++] = 2;
    opts[n] = "Back"; acts[n++] = 3;
    int k = menu("Friends", dev, opts, n, 0, false);
    int act = k < 0 ? 3 : acts[k];
    room_local_host = false;
    room_global = act == 4;
    if (act == 4) {
        snprintf(room_url, sizeof room_url, "%s", FRIENDS_URL);
        return true;
    }
    if (act == 0) {
        snprintf(room_url, sizeof room_url, "%s/api/v1/friends", cfg->server);
        return true;
    }
    if (act == 1) {
        if (!room_host_start()) {
            ui_message("Could not open a room on this Wii (code %d).\nCheck the Internet settings.", room_error());
            ui_wait_button();
            return false;
        }
        room_local_host = true;
        room_url[0] = 0;
        ui_message("Your room is open.\n\nFriends join with this address and code:\n%s   %s\n\n"
                   "Same network only. Keep Wii Store open.", room_address(), room_code());
        ui_wait_button();
        return true;
    }
    if (act == 2) {
        char text[40];
        snprintf(text, sizeof text, "%s", my_join);
        for (;;) {
            if (!ui_input_text("Address and room code, e.g. 192.168.1.20 4821", text, sizeof text))
                return false;
            if (join_url(text, room_url, sizeof room_url)) break;
            ui_message("Type the address, a space and the room code.\nExample: 192.168.1.20 4821");
            ui_wait_button();
        }
        snprintf(my_join, sizeof my_join, "%s", text);
        profile_save();
        return true;
    }
    return false;
}

void ui_friends(const ws_config_t *cfg, const ws_storage_t *dev)
{
    profile_load(cfg);
    if (!choose_room(cfg, dev)) return;
    char *nick = my_nick, *bio = my_bio;
    if (!nick[0]) {
        if (!ui_input_text("Nickname (2-16 letters or digits)", nick, 17)) return;
        profile_save();
    }
    char value[97] = "", body[640];
    const char *op = "poll";
    enum { ROOM, PEOPLE, PRIVATE } view = ROOM;
    char peer[17] = "";
    int psel = 0, scroll = 0;
    for (;;) {
        snprintf(body, sizeof body, "%s|%s|%s|%s|%s|%s", my_id, nick, avatar_names[my_avatar], bio,
                 op, value);
        http_response_t res = {0};
        int rc = room_post(body, &res);
        if (rc || res.status != 200 || !res.body || res.body_len > 32768) {
            int st = res.status;
            http_response_free(&res);
            if (st == 404 && !strcmp(op, "add")) {
                ui_message("No one has the friend code %s.", value);
                ui_wait_button();
                op = "poll"; value[0] = 0;
                continue;
            }
            if (st == 409 || (st == 400 && !strcmp(op, "poll"))) {
                /* Nicknames are unique: ask for another one and try again. */
                if (!ui_input_text(st == 409 ? "Nickname taken: choose another" : "Nickname: 2-16 letters or digits", nick, 17))
                    return;
                profile_save();
                op = "poll"; value[0] = 0;
                continue;
            }
            if (st == 404 && view == PRIVATE) {
                ui_message("%s has left the room.", peer);
                ui_wait_button();
                view = PEOPLE; op = "poll"; value[0] = 0;
                continue;
            }
            if (st == 429) { op = "poll"; value[0] = 0; continue; }
            bool invalid = st == 409 || st == 400;
            ui_message("%s", invalid ? "Nickname taken or invalid. Try another."
                       : room_url[0] ? "Room unavailable. Check the address and code."
                                     : "Friends unavailable. Check your computer.");
            if (invalid) nick[0] = 0;
            ui_wait_button();
            return;
        }
        op = "poll";
        value[0] = 0;
        static person_t people[MAX_PEOPLE];
        static line_t lines[MAX_LINES];
        int np = 0, nl = 0;
        char *save = NULL;
        for (char *line = strtok_r(res.body, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            char *f[6];
            int n = 0;
            while (n < 6) {
                f[n++] = line;
                char *sep = strchr(line, '|');
                if (!sep) break;
                *sep = 0;
                line = sep + 1;
            }
            if (n == 2 && *f[0] == 'C')
                snprintf(my_code, sizeof my_code, "%s", f[1]);
            else if (n == 6 && *f[0] == 'P' && np < MAX_PEOPLE)
                people[np++] = (person_t){f[1], f[4], f[5], *f[2] == '1', *f[3] == '1'};
            else if (n == 5 && *f[0] == 'M' && nl < MAX_LINES)
                lines[nl++] = (line_t){f[1], f[2], f[4], !strcmp(f[3], "invite"), !strcmp(f[3], "play")};
        }
        /* Friends list without me. */
        static person_t *friends[MAX_PEOPLE];
        int nf = 0;
        for (int i = 0; i < np; i++)
            if (strcasecmp(people[i].nick, nick)) friends[nf++] = &people[i];
        psel = clamp(psel, nf);
        const char *thread = view == PRIVATE ? peer : "";
        static line_t *shown[MAX_LINES];
        int ns = 0;
        for (int i = 0; i < nl; i++)
            if (!strcasecmp(peer_of(&lines[i], nick), thread)) shown[ns++] = &lines[i];
        if (view != PEOPLE) *seen_slot(thread) = ns;
        unsigned start = ticks;
        bool leave = false, refresh = false;
        while (!refresh && ticks - start < 120) {
            ws_button_t b = ui_poll_button();
            int visible = 5, maxscroll = ns > visible ? ns - visible : 0;
            if (scroll > maxscroll) scroll = maxscroll;
            int hover = -1;
            if (view == PEOPLE) {
                int top = psel / 5 * 5;
                for (int i = 0; i < 5 && top + i < nf; i++)
                    if (hit(42, 93 + i * 64, 556, 58)) hover = top + i;
                if (hover >= 0 && hover != psel) ui_sound(SOUND_FOCUS);
                if (hover >= 0) psel = hover;
            }
            if (b == BTN_HOME) { leave = true; break; }
            if (b == BTN_B || (b == BTN_A && hit(512, 420, 128, 60))) {
                if (view == PRIVATE) { view = PEOPLE; scroll = 0; refresh = true; break; }
                leave = true;
                break;
            }
            if (b == BTN_1 || (b == BTN_A && hit(108, 420, 98, 60))) {
                view = view == ROOM ? PEOPLE : ROOM;
                scroll = 0;
                refresh = true;
                break;
            }
            if (view == PEOPLE) {
                if (b == BTN_UP && psel > 0) psel--;
                if (b == BTN_DOWN && psel + 1 < nf) psel++;
                if (b == BTN_PLUS && nf) {
                    snprintf(value, sizeof value, "%s", friends[psel]->nick);
                    op = "star";
                    refresh = true;
                    break;
                }
                if (b == BTN_A && nf && (!pointing() || hover >= 0)) {
                    snprintf(peer, sizeof peer, "%s", friends[psel]->nick);
                    view = PRIVATE;
                    scroll = 0;
                    refresh = true;
                    break;
                }
            } else {
                if (b == BTN_UP && scroll < maxscroll) scroll++;
                if (b == BTN_DOWN && scroll > 0) scroll--;
            }
            if (b == BTN_2 || (b == BTN_A && hit(206, 420, 98, 60))) {
                const char *opts[] = {"Nickname", "About me", "Picture", "Back"};
                int a = menu("My profile", dev, opts, 4, 0, false);
                if (a == 0) ui_input_text("Nickname", nick, 17);
                if (a == 1) ui_input_text("About me", bio, 41);
                if (a == 2) my_avatar = pick_avatar(dev, my_avatar);
                if (a >= 0 && a <= 2) profile_save();
                refresh = true;
                break;
            }
            if (room_global && (b == BTN_MINUS || (b == BTN_A && hit(418, 420, 92, 60)))) {
                char code[20] = "";
                if (ui_input_text("Friend code, e.g. 1234-5678-9012", code, sizeof code) && *code) {
                    snprintf(value, sizeof value, "%s", code);
                    op = "add";
                }
                refresh = true;
                break;
            }
            bool invite = view != PEOPLE && (b == BTN_PLUS || (b == BTN_A && hit(310, 420, 108, 60)));
            if (view != PEOPLE && (invite || (b == BTN_A && (!pointing() || hit(12, 420, 96, 60))))) {
                char text[73] = "";
                if (ui_input_text(invite ? "Game and friend code" : "Write a message", text, sizeof text) &&
                    *text) {
                    if (view == PRIVATE)
                        snprintf(value, sizeof value, "@%s %s", peer, text);
                    else
                        snprintf(value, sizeof value, "%s", text);
                    op = invite ? "invite" : "say";
                    scroll = 0;
                }
                refresh = true;
                break;
            }

            /* Header */
            background(view == PEOPLE ? "Friends" : view == ROOM ? "Room chat" : "Private chat", dev);
            portrait(46, 62, 24, avatar_names[my_avatar]);
            label(78, 64, 16, BLUE, nick, 150);
            if (view == PRIVATE) {
                const char *icon = "";
                for (int i = 0; i < nf; i++)
                    if (!strcasecmp(friends[i]->nick, peer)) icon = friends[i]->icon;
                portrait(300, 62, 24, icon);
                label(332, 64, 16, INK, peer, 170);
                label(500, 64, 14, MUTED, "Only you two", 110);
            } else if (view == ROOM) {
                if (room_global && my_code[0]) {
                    char where[80];
                    snprintf(where, sizeof where, "Your friend code: %s", my_code);
                    label(250, 64, 15, BLUE, where, 350);
                } else if (room_local_host) {
                    char where[80];
                    snprintf(where, sizeof where, "Your room: %s   code %s", room_address(), room_code());
                    label(250, 64, 15, BLUE, where, 350);
                } else
                    label(250, 64, 15, MUTED, "Everyone in the room   /   Up, Down: scroll", 350);
            } else if (room_global && my_code[0]) {
                char where[80];
                snprintf(where, sizeof where, "Your friend code: %s", my_code);
                label(250, 64, 15, BLUE, where, 350);
            } else {
                label(250, 64, 15, MUTED, "A: private chat   /   +: favorite", 350);
            }

            if (view == PEOPLE) {
                if (!nf) center(320, 218, 21, MUTED, room_global ? "No friends yet. Press - and type a friend code."
                                                                : "Nobody else here yet. Share your invitation.", 520);
                int top = psel / 5 * 5;
                for (int i = top; i < nf && i < top + 5; i++) {
                    person_t *p = friends[i];
                    int y = 93 + (i - top) * 64;
                    panel(42, y, 556, 58, 14, i == psel);
                    portrait(54, y + 7, 44, p->icon);
                    label(110, y + 6, 18, INK, p->nick, 200);
                    label(110, y + 31, 15, MUTED, p->bio, 330);
                    int unread = 0;
                    for (int k = 0; k < nl; k++)
                        if (!strcasecmp(peer_of(&lines[k], nick), p->nick)) unread++;
                    unread -= *seen_slot(p->nick);
                    if (unread > 0) {
                        char n[8];
                        snprintf(n, sizeof n, "%d", unread > 99 ? 99 : unread);
                        box(330, y + 16, 30, 26, 13, BLUE);
                        center(345, y + 18, 15, WHITE, n, 28);
                    }
                    if (p->favorite) label(376, y + 16, 15, BLUE, "Favorite", 90);
                    box(478, y + 23, 11, 11, 5, p->online ? 0x1fb978ff : 0xb2c2d2ff);
                    label(496, y + 16, 15, p->online ? INK : MUTED, p->online ? "Online" : "Offline", 90);
                }
            } else {
                if (!ns)
                    center(320, 218, 22, MUTED,
                           view == ROOM ? "Say hello to your friends!" : "Start a private conversation.", 490);
                int first = ns - visible - scroll;
                if (first < 0) first = 0;
                for (int i = first, row = 0; i < ns && row < visible; i++, row++) {
                    line_t *l = shown[i];
                    int y = 93 + row * 64;
                    if (l->play) {
                        char note[140];
                        snprintf(note, sizeof note, "%s started %s", l->from, l->text);
                        box(320 - (text_width(note, 15) + 40) / 2, y + 14, text_width(note, 15) + 40, 30,
                            15, 0xe7f6ffff);
                        center(320, y + 19, 15, BLUE, note, 540);
                        continue;
                    }
                    bool mine = !strcasecmp(l->from, nick);
                    float tw = text_width(l->text, mine ? 18 : 17) + 40;
                    if (!mine && tw < text_width(l->from, 14) + 40) tw = text_width(l->from, 14) + 40;
                    if (l->invite && tw < text_width(l->from, 14) + 200) tw = text_width(l->from, 14) + 200;
                    int w = tw < 110 ? 110 : tw > 452 ? 452 : (int)tw;
                    if (mine) {
                        box(598 - w, y, w, 56, 16, l->invite ? AQUA : BLUE);
                        if (l->invite) label(598 - w + 16, y + 4, 13, WHITE, "GAME INVITATION", 200);
                        label(598 - w + 16, y + (l->invite ? 24 : 16), 18, WHITE, l->text, w - 32);
                    } else {
                        const char *icon = "";
                        for (int k = 0; k < np; k++)
                            if (!strcasecmp(people[k].nick, l->from)) icon = people[k].icon;
                        portrait(42, y + 8, 40, icon);
                        panel(92, y, w, 56, 16, l->invite);
                        label(108, y + 4, 14, BLUE, l->from, 160);
                        if (l->invite) label(120 + text_width(l->from, 14), y + 5, 13, AQUA, "GAME INVITATION", 160);
                        label(108, y + 26, 17, INK, l->text, w - 32);
                    }
                }
                if (scroll) center(320, 404, 13, MUTED, "Down: newer messages", 300);
            }
            foot();
            if (view == PEOPLE)
                badge(22, 439, "A", "Chat");
            else
                badge(22, 439, "A", "Write");
            badge(116, 439, "1", view == ROOM ? "Friends" : "Room");
            badge(212, 439, "2", "Profile");
            badge(310, 439, "+", view == PEOPLE ? "Favorite" : "Invite");
            if (room_global) badge(418, 439, "-", "Add friend");
            badge(520, 439, "B", view == PRIVATE ? "Back" : "Leave");
            present();
        }
        http_response_free(&res);
        if (leave) return;
    }
}

int ui_disc_detail(const ws_installed_t *item)
{
    bool wii = !strcmp(item->platform, "discwii");
    const char *wii_opts[] = {"Play disc (Wii Menu)", "Online & USB Loader GX", "Back"};
    const char *gc_opts[] = {"Play disc with Nintendont", "Back"};
    int k = menu(item->name, NULL, wii ? wii_opts : gc_opts, wii ? 3 : 2, 0, true);
    if (k == 0)
        return 1;
    return wii && k == 1 ? 2 : 0;
}
