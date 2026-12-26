#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mods.h"
#include "covers.h"
#include "http.h"
#include "install.h"
#include "music.h"
#include "paint.h"
#include "saves.h"
#include "ui.h"
#include "ws_json.h"

#define ROWS 5
#define MAX_OPTIONS 40

static void say(const char *text)
{
    ui_message("%s", text);
    ui_wait_button();
}

static ws_json_val_t *ask(const char *url)
{
    http_response_t r = {0};
    ws_json_val_t *root = http_get(url, &r) == 0 && r.status == 200 ? ws_json_parse(r.body) : NULL;
    http_response_free(&r);
    return root;
}

static void footer(const char *a, const char *extra_key, const char *extra)
{
    box(0, 420, 640, 60, 0, WHITE);
    badge(43, 439, "B", "Back");
    if (extra) badge(240, 439, extra_key, extra);
    badge(476, 439, "A", a);
}

/* A page of rows: two lines each, the second one smaller. Returns the row, -1 back, -2 plus. */
typedef void (*row_fn)(const void *data, int i, char *top, char *side, char *under, int len);
static int rows(const char *title, const char *head, const void *data, int count, int sel, row_fn row,
                const char *a, const char *plus)
{
    for (;;) {
        ws_button_t b = ui_poll_button();
        int top = sel / ROWS * ROWS, hover = -1;
        for (int i = 0; i < ROWS && top + i < count; i++)
            if (hit(48, 108 + i * 61, 544, 56)) hover = i + top;
        if (hover >= 0 && hover != sel) { ui_sound(SOUND_FOCUS); sel = hover; }
        if (b == BTN_B || b == BTN_HOME || (b == BTN_A && hit(0, 420, 160, 60))) return -1;
        if (plus && (b == BTN_PLUS || (b == BTN_A && hit(220, 420, 210, 60)))) return -2;
        if (b == BTN_A && (!pointing() || hover >= 0 || hit(450, 420, 190, 60))) return sel;
        if (b == BTN_DOWN && sel + 1 < count) sel++;
        if (b == BTN_UP && sel > 0) sel--;
        if (b == BTN_RIGHT && top + ROWS < count) sel = top + ROWS;
        if (b == BTN_LEFT && top > 0) sel = top - ROWS;

        background(title, NULL);
        label(50, 78, 18, BLUE, head, 430);
        if (count > ROWS) {
            char page[24];
            snprintf(page, sizeof page, "%d / %d", sel + 1, count);
            center(560, 79, 16, MUTED, page, 90);
        }
        top = sel / ROWS * ROWS;
        for (int i = 0; i < ROWS && top + i < count; i++) {
            char one[96] = "", side[40] = "", two[160] = "";
            float y = 108 + i * 61;
            row(data, top + i, one, side, two, sizeof one);
            panel(48, y, 544, 56, 16, top + i == sel);
            label(68, y + 8, 19, INK, one, *side ? 370 : 500);
            if (*side) center(520, y + 9, 16, BLUE, side, 130);
            label(68, y + 33, 14, MUTED, two, 500);
        }
        footer(a, "+", plus);
        present();
    }
}

static void mod_row(const void *data, int i, char *top, char *side, char *under, int len)
{
    const ws_json_val_t *m = ws_json_arr_get(data, i);
    double mb = ws_json_u64(m, "size", 0) / 1e6;
    snprintf(top, len, "%s", ws_json_str(m, "name", ""));
    if (mb > 0) snprintf(side, 40, mb < 10 ? "%.1f MB" : "%.0f MB", mb);
    const char *about = ws_json_str(m, "about", "");
    snprintf(under, 160, "%s%s%s", ws_json_str(m, "author", ""), *about ? "  /  " : "", about);
}

typedef struct {
    const ws_json_val_t *list;
    int pick[MAX_OPTIONS];
} options_t;

static void option_row(const void *data, int i, char *top, char *side, char *under, int len)
{
    const options_t *o = data;
    const ws_json_val_t *opt = ws_json_arr_get(o->list, i);
    const ws_json_val_t *name = o->pick[i] ? ws_json_arr_get(ws_json_get(opt, "choices"), o->pick[i] - 1) : NULL;
    (void)side;
    snprintf(top, len, "%s", ws_json_str(opt, "name", "Option"));
    snprintf(under, 160, "%s", !name ? "Off" : name->type == WS_JSON_STR && *name->u.str ? name->u.str : "On");
}

/* Waits for the computer. Returns the last answer, or NULL when left with B or out of reach. */
static ws_json_val_t *follow(const char *url, const char *title)
{
    for (int lost = 0, t = 0;;) {
        ws_json_val_t *job = ask(url);
        if (!job && ++lost > 5) {
            say("Lost contact with the computer.\nKeep Wii Store open there and try again.");
            return NULL;
        }
        if (job) {
            lost = 0;
            if (!ws_json_u64(job, "running", 0)) {
                if (!ws_json_u64(job, "failed", 0)) return job;
                say(ws_json_str(job, "message", "The mod could not be added."));
                ws_json_free(job);
                return NULL;
            }
        }
        char line[160];
        snprintf(line, sizeof line, "%s", job ? ws_json_str(job, "message", "") : "Waiting for the computer...");
        ws_json_free(job);
        for (int i = 0; i < 45; i++) {
            if (ui_poll_button() == BTN_B) return NULL; /* the computer goes on by itself */
            ui_loading(title, line, t++);
        }
    }
}

static bool post(const char *url)
{
    http_response_t r = {0};
    int rc = http_post(url, "", &r), status = r.status;
    http_response_free(&r);
    if (rc == 0 && status == 202) return true;
    say(status == 409 ? "The computer is busy with another mod.\nTry again in a moment."
                      : "The computer did not answer.\nKeep Wii Store open there and try again.");
    return false;
}

/* SD or USB, when both are there. */
static ws_storage_t *where(ws_storage_t *devs, ws_storage_t *dev)
{
    if (!devs[DEV_SD].mounted || !devs[DEV_USB].mounted) return dev;
    char text[2][64];
    const char *labels[2] = {text[0], text[1]};
    for (int i = 0; i < 2; i++) {
        storage_refresh_free(&devs[i]);
        snprintf(text[i], sizeof text[i], "%s   %.1f GiB free", i == DEV_SD ? "SD card" : "USB drive",
                 devs[i].free_bytes / 1073741824.);
    }
    int k = ui_choose("Where do you want the game with the mod?", labels, 2, dev->id == DEV_SD ? 0 : 1);
    return k < 0 ? NULL : &devs[k];
}

/* The copy has an ID of its own: remember whose cover to show. */
static void note_cover(const ws_storage_t *dev, const char *made, const char *base)
{
    char path[96];
    snprintf(path, sizeof path, "%sapps/wii-store", dev->root);
    mkdir(path, 0777);
    strcat(path, "/covers");
    mkdir(path, 0777);
    snprintf(path + strlen(path), 16, "/%s.base", made);
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs(base, f);
        fclose(f);
    }
}

static void add_mod(const ws_config_t *cfg, ws_storage_t *devs, ws_storage_t *dev, const ws_installed_t *game,
                    const ws_json_val_t *mod)
{
    char url[320], name[96];
    snprintf(name, sizeof name, "%s", ws_json_str(mod, "name", "Mod"));
    snprintf(url, sizeof url, "%s/api/v1/mods/%s/%s", cfg->server, game->id, ws_json_str(mod, "id", ""));
    if (!post(url)) return;
    ws_json_val_t *job = follow(url, "Mods");
    if (!job) return;

    options_t o = {.list = ws_json_get(job, "options")};
    int count = ws_json_arr_len(o.list), sel = 0;
    if (count > MAX_OPTIONS) count = MAX_OPTIONS;
    for (int i = 0; i < count; i++) o.pick[i] = ws_json_u64(ws_json_arr_get(o.list, i), "selected", 0);
    char head[128];
    snprintf(head, sizeof head, "%s", name);
    for (;;) {
        int k = rows("Mods", head, &o, count, sel, option_row, "Change", "Add mod");
        if (k == -1) { ws_json_free(job); return; }
        if (k == -2) break;
        sel = k;
        int n = ws_json_arr_len(ws_json_get(ws_json_arr_get(o.list, k), "choices"));
        o.pick[k] = (o.pick[k] + 1) % (n + 1);
    }
    ws_json_free(job);
    ws_storage_t *to = where(devs, dev);
    if (!to) return;

    char build[448];
    int used = snprintf(build, sizeof build, "%s?o=", url);
    for (int i = 0; i < count; i++)
        used += snprintf(build + used, sizeof build - used, "%s%d", i ? "," : "", o.pick[i]);
    if (!post(build)) return;
    job = follow(url, "Mods");
    if (!job) return;
    ws_game_t made = {0};
    snprintf(made.id, sizeof made.id, "%s", ws_json_str(job, "id", ""));
    snprintf(made.title, sizeof made.title, "%.64s", name);
    strcpy(made.platform, "wii");
    ws_json_free(job);
    if (strlen(made.id) != 6 || catalog_fetch_detail(cfg->server, &made)) {
        say("The computer did not send the game.\nTry again.");
        return;
    }
    if (storage_game_installed(to, made.id)) {
        say("This mod is already in My games.");
        return;
    }
    ws_install_result_t r = install_interactive(cfg->server, &made, to);
    if (r == INST_OK) {
        note_cover(to, made.id, game->id);
        ui_message("%s is in My games.\nThe original game is unchanged.", name);
    } else
        ui_message("%s", r == INST_NO_SPACE ? "Not enough space.\nA mod needs room for a second copy of the game."
                         : r == INST_CANCELLED ? "Cancelled.\nChoose the mod again to go on."
                                               : "The transfer stopped.\nChoose the mod again to go on.");
    ui_wait_button();
}

void run_mods(const ws_config_t *cfg, ws_storage_t *devs, ws_storage_t *dev, const ws_installed_t *game)
{
    if (!cfg->desktop || !cfg->server[0]) {
        say("Your computer adds the mods for you.\n\nOpen Wii Store on the computer and share,\nthen choose Connect a computer here.");
        return;
    }
    char url[256];
    snprintf(url, sizeof url, "%s/api/v1/mods/%s", cfg->server, game->id);
    ui_message("Looking for mods for\n%s...", game->name);
    ws_json_val_t *root = ask(url);
    if (!root) {
        say("Cannot reach the computer, or its Wii Store\nis too old for mods. Update it and share again.");
        return;
    }
    const ws_json_val_t *mods = ws_json_get(root, "mods");
    int count = ws_json_arr_len(mods), sel = 0;
    if (!count) {
        say(ws_json_str(root, "error", "No mods for this game yet.\nYou can add your own ZIP on the computer."));
        ws_json_free(root);
        return;
    }
    bool here = ws_json_u64(root, "here", 0);
    while ((sel = rows("Mods", game->name, mods, count, sel, mod_row, "Choose", NULL)) >= 0) {
        if (!here) {
            if (!ws_json_u64(root, "backups", 0)) {
                say("The computer needs a copy of this game first.\n\nThere, stop sharing, turn on\n\"Allow game backups from Wii\" and share again.");
                continue;
            }
            char text[96];
            snprintf(text, sizeof text, "Send it now  (%.1f GB, only once)", game->size_bytes / 1e9);
            const char *opts[] = {text, "Not now"};
            if (ui_choose("The computer needs a copy of this game", opts, 2, 0) != 0) continue;
            if (!copy_disc(cfg->server, game)) {
                ui_wait_button();
                continue;
            }
            here = true;
        }
        add_mod(cfg, devs, dev, game, ws_json_arr_get(mods, sel));
    }
    ws_json_free(root);
}
