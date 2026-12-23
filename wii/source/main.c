#include "music.h"
/*
 * wii-store — install games from your home library and homebrew from Open Shop
 * Channel directly to SD/USB on the Wii.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "config.h"
#include "http.h"
#include "storage.h"
#include "catalog.h"
#include "homebrew.h"
#include "install.h"
#include "ui.h"
#include "saves.h"
#include "artwork.h"
#include <strings.h>
#include "play.h"
#include "disc.h"
#include "stats.h"
#include "room.h"
#include "dbg.h"
#include "covers.h"
#include "ws_json.h"
#include <unistd.h>
#include <sys/stat.h>
#include <ogc/lwp_watchdog.h>
#include "update.h"
#include "version.h"

static const char *result_text(ws_install_result_t r)
{
    switch (r) {
    case INST_OK:
        return "Installed! Choose Play in Manage installed.";
    case INST_NO_SPACE:
        return "Not enough free space on target drive.";
    case INST_SERVER_ERROR:
        return "Server is not responding.";
    case INST_PREPARE_FAILED:
        return "Server failed to prepare the game.";
    case INST_DOWNLOAD_FAILED:
        return "Download interrupted: retry to resume.";
    case INST_CANCELLED:
        return "Cancelled. Retry anytime to resume.";
    }
    return "?";
}

static void run_games(const ws_config_t *cfg, ws_storage_t *dev)
{
    char query[128] = "";
    char cat_filter[32] = "";
    int cat_idx = -1; /* -1 = ALL */
    int sel = 0;

    int folder = cfg->desktop ? 0 : -1;
    ws_catalog_t cat = {0};
    unsigned previous = 0;
    bool reload = true;
    for (;;) {
        if (reload) {
            catalog_free(&cat);
            if (catalog_browse(cfg->server, query, cat_filter, folder, &cat)) {
                ui_message("Cannot open this folder. Check desktop sharing.");
                ui_wait_button();
                break;
            }
            reload = false;
            sel = 0;
            if (previous) {
                for (int i = 0; i < cat.count; i++)
                    if (cat.games[i].directory == previous)
                        sel = i;
                previous = 0;
            }
        }
        const char *preview = cfg->desktop ? cfg->server : NULL;
        int g = ui_game_list(&cat, sel, dev, query, cat_filter, preview);
        if (g == -1)
            break;
        if (g == -2) {
            if (query[0] || cat_filter[0]) {
                query[0] = cat_filter[0] = 0;
                cat_idx = -1;
            } else if (folder > 0) {
                previous = folder;
                folder = cat.parent;
            } else
                break;
            reload = true;
            continue;
        }
        if (g == -3) {
            reload = ui_input_text("Search this folder and subfolders", query, sizeof(query));
            continue;
        }
        if (g == -4 || g == -5) {
            if (cat.cat_count) {
                if (g == -5)
                    cat_idx = cat_idx + 1 >= cat.cat_count ? -1 : cat_idx + 1;
                else
                    cat_idx = cat_idx < 0 ? cat.cat_count - 1 : cat_idx - 1;
                snprintf(cat_filter, sizeof(cat_filter), "%s",
                         cat_idx < 0 ? "" : cat.categories[cat_idx]);
                reload = true;
            }
            continue;
        }
        sel = g;
        ws_game_t *game = &cat.games[g];
        if (game->directory) {
            folder = game->directory;
            reload = true;
            continue;
        }
        bool installed = storage_game_installed(dev, game->id);
        if (!ui_game_detail(game, dev, installed, preview))
            continue;

        ws_install_result_t r = install_interactive(cfg->server, game, dev);
        ui_message("\n\n%s\n\nPress any button.", result_text(r));
        ui_wait_button();
    }
    catalog_free(&cat);
}

static void online_install(const char *server, const ws_homebrew_t *row, ws_storage_t *dev)
{
    char url[256];
    snprintf(url, sizeof url, "%s/api/v1/online/%s", server, row->name);
    http_response_t r = {0};
    int rc = http_post(url, "", &r);
    bool started = !rc && r.status == 202;
    http_response_free(&r);
    if (!started) {
        ui_message("Request unavailable. Refresh the catalog or finish the active download.");
        return;
    }
    ws_game_t game = {0};
    snprintf(game.title, sizeof game.title, "%s", row->display_name);
    snprintf(game.platform, sizeof game.platform, "%s",
             strcmp(row->platform, "gamecube") ? "wii" : "gamecube");
    for (;;) {
        if (http_get(url, &r) || r.status != 200) {
            http_response_free(&r);
            ui_message("Lost contact with the desktop app.");
            return;
        }
        ws_json_val_t *root = ws_json_parse(r.body);
        http_response_free(&r);
        if (!root) {
            ui_message("Invalid server response.");
            return;
        }
        bool running = ws_json_u64(root, "running", 0);
        const char *message = ws_json_str(root, "message", "Unknown error");
        snprintf(game.id, sizeof game.id, "%s", ws_json_str(root, "id", ""));
        ui_message("%s\n%s\n%s", game.title, message, running ? "B   Cancel" : "");
        ws_json_free(root);
        if (!running)
            break;
        for (int i = 0; i < 20; i++) {
            if (ui_poll_button() == BTN_B) {
                strcat(url, "/cancel");
                http_post(url, "", &r);
                http_response_free(&r);
                ui_message("Download cancelled.");
                return;
            }
            usleep(50000);
        }
    }
    if (strlen(game.id) != 6)
        return;
    if (storage_game_installed(dev, game.id) && !ui_game_detail(&game, dev, true, server)) {
        ui_message("Kept existing installation.");
        return;
    }
    ui_message("%s", result_text(install_interactive(server, &game, dev)));
}

static void run_online(const ws_config_t *cfg, ws_storage_t *dev)
{
    int page = 1, sel = 0;
    ws_filters_t filters = {0};
    filters.home = 1;
    for (;;) {
        ws_hb_catalog_t rows = {0};
        ui_message("Loading catalog...");
        int rc = online_fetch(cfg->server, page, &filters, &rows);
        if (rc) {
            homebrew_free(&rows);
            ui_message(rc == -2   ? "Enable Roms Games before starting desktop sharing."
                       : rc == -3 ? "Update the desktop app to use filters."
                                  : "Cannot load catalog. Check the computer and network.");
            ui_wait_button();
            return;
        }
        if (rows.loading) {
            homebrew_free(&rows);
            ui_message("Indexing games on your computer...\nB   Back");
            for (int i = 0; i < 20; ++i) {
                if (ui_poll_button() == BTN_B)
                    return;
                usleep(50000);
            }
            continue;
        }
        for (;;) {
            int k = ui_online_list(&rows, sel, dev, page, cfg->server, &filters);
            if (k == -1 || k == -2) {
                homebrew_free(&rows);
                return;
            }
            if (k == -3 || k == -6) {
                bool apply =
                    k == -3 ? ui_input_text("Search by title", filters.query, sizeof filters.query)
                            : ui_filters(&filters, dev);
                if (!apply)
                    continue;
                filters.home = 0;
                page = 1;
                sel = 0;
                break;
            }
            if (k == -7) {
                filters.gc = !filters.gc;
                filters.year = 0;
                page = 1;
                sel = 0;
                break;
            }
            if (k == -5 && filters.home) {
                filters.home = 0;
                page = 1;
                sel = 0;
                break;
            }
            if (k == -8) {
                filters.home = 1;
                sel = 0;
                break;
            }
            if (k == -4 || k == -5) {
                page += k == -4 ? -1 : 1;
                sel = 0;
                break;
            }
            if (k < 0 || k >= rows.count)
                continue;
            sel = k;
            if (!ui_online_confirm(&rows.apps[k], dev, cfg->server))
                continue;
            online_install(cfg->server, &rows.apps[k], dev);
            ui_wait_button();
        }
        homebrew_free(&rows);
    }
}

/* Fetches the homebrew catalog in a thread behind the animated loading screen. */
static struct {
    const char *server, *query, *category;
    ws_hb_catalog_t *out;
    int rc;
    volatile bool done;
} hbjob;

static void *hb_fetch_job(void *arg)
{
    (void)arg;
    hbjob.rc = homebrew_fetch(hbjob.server, hbjob.query, hbjob.category, hbjob.out);
    hbjob.done = true;
    return NULL;
}

static int fetch_homebrew(const char *server, const char *query, const char *category,
                          ws_hb_catalog_t *out)
{
    static u8 stack[32 * 1024] ATTRIBUTE_ALIGN(32);
    hbjob.server = server;
    hbjob.query = query;
    hbjob.category = category;
    hbjob.out = out;
    hbjob.done = false;
    lwp_t th;
    if (LWP_CreateThread(&th, hb_fetch_job, NULL, stack, sizeof stack, 20) < 0)
        return homebrew_fetch(server, query, category, out);
    for (int t = 0; !hbjob.done; t++) {
        ui_poll_button();
        ui_loading("Open Shop Channel", "Loading apps...", t);
    }
    LWP_JoinThread(th, NULL);
    return hbjob.rc;
}

/* Games Shop without config.ini: type the computer's address and pairing code once. */
static bool pair_computer(ws_config_t *cfg, ws_storage_t *dev)
{
    ui_message("Games Shop shows the games on your computer.\n\n"
               "Open Wii Store on your Mac or PC on this network.\n"
               "It shows an address and a six-digit code: type them next.");
    if (ui_wait_button() == BTN_B) return false;
    static char text[40];
    for (;;) {
        if (!ui_input_text("Address and code, e.g. 192.168.1.10 123456", text, sizeof text))
            return false;
        unsigned a, b, c, d;
        char sep, code[7] = "";
        if (sscanf(text, "%u.%u.%u.%u%c%6s", &a, &b, &c, &d, &sep, code) != 6 || a > 255 || b > 255 ||
            c > 255 || d > 255 || strlen(code) != 6 || strspn(code, "0123456789") != 6) {
            ui_message("Type the address, a space and the six-digit code.\nExample: 192.168.1.10 123456");
            ui_wait_button();
            continue;
        }
        static bool net;
        if (!net) {
            ui_message("Connecting to the network...");
            net = http_init() == 0;
        }
        char url[96];
        snprintf(url, sizeof url, "http://%u.%u.%u.%u:8090/pair/%s", a, b, c, d, code);
        ui_message("Pairing with %u.%u.%u.%u...", a, b, c, d);
        http_response_t r = {0};
        int rc = net ? http_get(url, &r) : -1;
        const char *line = !rc && r.status == 200 && r.body ? strstr(r.body, "server = http://") : NULL;
        if (!line) {
            ui_message("%s", !rc && r.status == 403 ? "Wrong code. Check the code shown on your computer."
                                                    : "No Wii Store found at that address.\nIs the computer app open and sharing?");
            http_response_free(&r);
            ui_wait_button();
            continue;
        }
        char path[64];
        snprintf(path, sizeof path, "%sapps/wii-store/config.ini", dev->root);
        FILE *f = fopen(path, "w");
        u64 t = gettime();
        if (f) {
            fprintf(f, "%.*s", (int)strcspn(line, "\r\n"), line);
            fprintf(f, "\nchat_id = %08x%08x%08x%08x\n", (unsigned)(t >> 32), (unsigned)t,
                     (unsigned)(t * 2654435761u), (unsigned)(t ^ 0x5753));
            fclose(f);
        }
        http_response_free(&r);
        if (!f || config_load(cfg, path) != 0 || !cfg->server[0]) {
            ui_message("Paired, but config.ini could not be saved on %s.", dev->name);
            ui_wait_button();
            return false;
        }
        ui_message("Paired with your computer.\nGames Shop is ready.");
        ui_wait_button();
        return true;
    }
}

static void run_homebrew_in(const ws_config_t *cfg, ws_storage_t *dev, const char *category,
                            const char *search)
{
    char query[128];
    char cat_filter[32];
    snprintf(query, sizeof query, "%s", search ? search : "");
    snprintf(cat_filter, sizeof cat_filter, "%s", category ? category : "");
    int cat_idx = -1;
    int sel = 0;

    ws_hb_catalog_t hb;
    covers_open(dev->root);
    if (fetch_homebrew(cfg->server, query, cat_filter, &hb) != 0) {
        ui_message("Could not load Open Shop Channel (error %d).\n%s", http_error,
                   http_error == 1 ? "The Wii cannot look up hbb1.oscwii.org: check DNS in Internet settings."
                   : http_error == 3 ? "The Wii cannot reach the Internet from this network."
                   : "Try again in a moment.");
        ui_wait_button();
        return;
    }

    for (;;) {
        int a = ui_hb_list(&hb, sel, dev, query, cat_filter, cfg->server);
        if (a == -1 || a == -2)
            break;
        if (a == -3) {
            if (ui_input_text("Search homebrew", query, sizeof(query))) {
                homebrew_free(&hb);
                fetch_homebrew(cfg->server, query, cat_filter, &hb);
                sel = 0;
            }
            continue;
        }
        if (a == -4 || a == -5) {
            if (hb.cat_count > 0) {
                if (a == -5)
                    cat_idx = cat_idx + 1 >= hb.cat_count ? -1 : cat_idx + 1;
                else
                    cat_idx = (cat_idx < 0) ? hb.cat_count - 1 : cat_idx - 1;
                if (cat_idx >= 0)
                    snprintf(cat_filter, sizeof(cat_filter), "%s", hb.categories[cat_idx]);
                else
                    cat_filter[0] = '\0';
                homebrew_free(&hb);
                fetch_homebrew(cfg->server, query, cat_filter, &hb);
                sel = 0;
            }
            continue;
        }

        sel = a;
        const ws_homebrew_t *app = &hb.apps[a];
        storage_refresh_free(dev);
        if (!ui_hb_detail(app, dev, cfg->server))
            continue;
        if (app->installed_size && app->installed_size + 67108864ULL > dev->free_bytes) {
            ui_message("Not enough space. Free space in Manage installed.");
            ui_wait_button();
            continue;
        }

        int rc = homebrew_install(cfg->server, app, dev->root, ui_progress, NULL);
        storage_refresh_free(dev);
        if (rc == 0)
            ui_message("Installed %s on %s.", app->display_name, dev->name);
        else if (rc == -2)
            ui_message("\n\nCancelled.\n\nPress any button.");
        else
            ui_message("\n\nHomebrew install failed.\n\nPress any button.");
        ui_wait_button();
    }
    homebrew_free(&hb);
}


static void run_homebrew(const ws_config_t *cfg, ws_storage_t *dev)
{
    run_homebrew_in(cfg, dev, "", "");
}

static bool net_ready;
static volatile bool bg_net_trying;
static bool ensure_net(void)
{
    for (int t = 0; bg_net_trying; t++) {
        if (ui_poll_button() == BTN_B) return false;
        ui_loading("Network", "Connecting to the network...", t);
    }
    if (!net_ready) {
        ui_message("Connecting to the network...");
        net_ready = http_init() == 0;
    }
    return net_ready;
}

static bool load_library(ws_storage_t *dev, const char *section, ws_installed_t **out, int *out_count);
static void play_item(const ws_config_t *cfg, ws_storage_t *dev, ws_installed_t cur);
static void open_item(const ws_config_t *cfg, ws_storage_t *dev, ws_installed_t cur);
static ws_hb_catalog_t *shop_hb;
static int by_release(const void *p, const void *q)
{
    const ws_homebrew_t *a = &shop_hb->apps[*(const int *)p], *b = &shop_hb->apps[*(const int *)q];
    return a->released < b->released ? 1 : a->released > b->released ? -1 : 0;
}

/* Games Shop on the Wii alone: your games, then free homebrew games from Open Shop Channel. */
static void run_games_shop(const ws_config_t *cfg, ws_storage_t *dev)
{
    static const char *picks[] = {"supertux", "cavestory", "VVVVVV", "neverball", "openttd",
                                  "ClassiCube", "abuse", "chromono", "tetwiis", "SpaceCadetPinball"};
    ws_hb_catalog_t hb;
    memset(&hb, 0, sizeof hb);
    covers_open(dev->root);
    if (!ensure_net() || fetch_homebrew("", "", "games", &hb) != 0) {
        memset(&hb, 0, sizeof hb);
        ui_message("Homebrew games are unavailable right now.\nYour own games are still here.");
        ui_wait_button();
    }
    static int newest[16], chosen[16];
    int nrow[2] = {0, 0};
    int order[512], n = hb.count < 512 ? hb.count : 512;
    for (int i = 0; i < n; i++) order[i] = i;
    shop_hb = &hb;
    qsort(order, n, sizeof *order, by_release);
    for (int i = 0; i < n && nrow[0] < 12; i++) newest[nrow[0]++] = order[i];
    for (unsigned k = 0; k < sizeof picks / sizeof *picks && nrow[1] < 16; k++)
        for (int i = 0; i < hb.count; i++)
            if (!strcasecmp(hb.apps[i].name, picks[k])) { chosen[nrow[1]++] = i; break; }
    const int *const rows[2] = {newest, chosen};
    int row = 0, col = 0;
    for (;;) {
        ws_installed_t *mine;
        int count;
        if (!load_library(dev, "Games Shop", &mine, &count)) break;
        /* Only games here: homebrew apps live in My games. */
        int games = 0;
        for (int i = 0; i < count; i++)
            if (strcmp(mine[i].platform, "app")) mine[games++] = mine[i];
        int k = ui_games_shop(mine, games, &hb, rows, nrow, dev, &row, &col);
        if (k >= 0 && k < 1000) {
            ws_installed_t cur = mine[k];
            free(mine);
            open_item(cfg, dev, cur);
            continue;
        }
        free(mine);
        if (k == -1) break;
        ws_config_t own = *cfg;
        own.server[0] = 0; /* homebrew games always come straight from Open Shop Channel */
        if (k == -2) { run_homebrew_in(&own, dev, "games", ""); continue; }
        if (k == -3) {
            char q[64] = "";
            if (ui_input_text("Search homebrew games", q, sizeof q) && *q) run_homebrew_in(&own, dev, "games", q);
            continue;
        }
        const ws_homebrew_t *app = &hb.apps[k - 1000];
        storage_refresh_free(dev);
        if (!ui_hb_detail(app, dev, "")) continue;
        if (app->installed_size && app->installed_size + 67108864ULL > dev->free_bytes) {
            ui_message("Not enough space on %s.", dev->name);
            ui_wait_button();
            continue;
        }
        int rc = homebrew_install("", app, dev->root, ui_progress, NULL);
        storage_refresh_free(dev);
        if (rc) {
            ui_message(rc == -2 ? "Cancelled." : "Could not install %s.", app->display_name);
            ui_wait_button();
            continue;
        }
        ui_message("%s is installed.\n\nPress A to play now, B to stay in the shop.", app->display_name);
        if (ui_wait_button() == BTN_A) {
            ws_installed_t it;
            memset(&it, 0, sizeof it);
            snprintf(it.name, sizeof it.name, "%s", app->name);
            snprintf(it.platform, sizeof it.platform, "app");
            snprintf(it.path, sizeof it.path, "%sapps/%s", dev->root, app->name);
            ui_message("Starting %s...", app->display_name);
            ui_message("%s", play_installed(&it, dev));
            ui_wait_button();
        }
    }
    homebrew_free(&hb);
}

static void run_queue(const ws_config_t *cfg, ws_storage_t *dev)
{
    ws_catalog_t q;
    ui_message("Checking remote queue on %s ...", cfg->server);
    if (catalog_fetch_queue(cfg->server, &q) != 0) {
        ui_message("Failed to fetch remote queue.");
        ui_wait_button();
        return;
    }
    if (q.count == 0) {
        ui_message("Remote queue is empty.\nSend games from the PC app (LAN or Tailscale)!");
        catalog_free(&q);
        ui_wait_button();
        return;
    }
    ui_message("Found %d queued game(s). Installing to %s...", q.count, dev->name);
    for (int i = 0; i < q.count; i++) {
        ws_game_t *g = &q.games[i];
        ui_message("\n[%d/%d] %s (%s)", i + 1, q.count, g->title, g->id);
        ws_install_result_t r = install_game(cfg->server, g, dev, ui_progress, NULL);
        ui_message("\n%s", result_text(r));
        if (r == INST_OK)
            catalog_dequeue(cfg->server, g->id);
        if (r == INST_CANCELLED)
            break;
    }
    catalog_free(&q);
    ui_message("\nDone. Press any button.");
    ui_wait_button();
}

/* Games by title, apps after them. */
static int largest_first(const void *p, const void *q)
{
    const ws_installed_t *a = p, *b = q;
    int app_a = !strcmp(a->platform, "app"), app_b = !strcmp(b->platform, "app");
    if (app_a != app_b) return app_a - app_b;
    return strcasecmp(a->name, b->name);
}


/* Offers to install a loader from Open Shop Channel when it is missing. */
static void ensure_loader(const ws_config_t *cfg, ws_storage_t *dev, const char *dir, const char *title)
{
    char path[96];
    snprintf(path, sizeof path, "sd:/apps/%s/boot.dol", dir);
    if (access(path, F_OK) == 0) return;
    snprintf(path, sizeof path, "%sapps/%s/boot.dol", dev->root, dir);
    if (access(path, F_OK) == 0 || !cfg->server[0]) return;
    ui_message("%s is needed to play this game.\n\nA: install it now from Open Shop Channel\nB: not now", title);
    if (ui_wait_button() != BTN_A) return;
    ws_hb_catalog_t hb = {0};
    ui_message("Looking up %s...", title);
    int found = -1;
    if (homebrew_fetch(cfg->server, title, "", &hb) == 0)
        for (int i = 0; i < hb.count; i++)
            if (!strcasecmp(hb.apps[i].name, dir)) found = i;
    int rc = found < 0 ? -1 : homebrew_install(cfg->server, &hb.apps[found], dev->root, ui_progress, NULL);
    storage_refresh_free(dev);
    ui_message(rc == 0 ? "%s installed. Starting the game..." : "Could not install %s.\nUse Open Shop Channel.", title);
    homebrew_free(&hb);
    if (rc) ui_wait_button();
}

static struct {
    ws_storage_t *dev;
    ws_installed_t *items, disc;
    int count;
    volatile int stage;
    volatile bool found, done;
} scan;

static void *scan_games(void *arg)
{
    (void)arg;
    scan.items = NULL;
    scan.count = 0;
    storage_list_installed(scan.dev, &scan.items, &scan.count);
    if (scan.count > 1)
        qsort(scan.items, scan.count, sizeof *scan.items, largest_first);
    dbg("scan: %d games", scan.count);
    scan.stage = 1;
    scan.found = disc_probe(&scan.disc);
    dbg("disc: %d %s", scan.found, scan.found ? scan.disc.name : "");
    scan.done = true;
    return NULL;
}

/* Lists the disc and the games on the drive behind the loading screen; false if left with B. */
static bool load_library(ws_storage_t *dev, const char *section, ws_installed_t **out, int *out_count)
{
    {
        /* The drive can take seconds to spin up: scan in a thread behind a loading screen. */
        static u8 stack[32 * 1024] ATTRIBUTE_ALIGN(32);
        static lwp_t th = LWP_THREAD_NULL;
        if (th != LWP_THREAD_NULL) {
            /* A scan left with B is still running: let it finish first. */
            for (int t = 0; !scan.done; t++) {
                ui_poll_button();
                ui_loading(section, "Looking for your games...", t);
            }
            LWP_JoinThread(th, NULL);
            th = LWP_THREAD_NULL;
            free(scan.items);
        }
        scan.dev = dev;
        scan.stage = 0;
        scan.done = false;
        if (LWP_CreateThread(&th, scan_games, NULL, stack, sizeof stack, 20) < 0) {
            th = LWP_THREAD_NULL;
            scan_games(NULL);
        }
        bool back = false;
        for (int t = 0; !scan.done || t < 10; t++) {
            if (ui_poll_button() == BTN_B) { back = true; break; }
            ui_loading(section, scan.stage ? "Reading the disc in the drive..." : "Looking for your games...", t);
        }
        if (back) return false;
        if (th != LWP_THREAD_NULL) LWP_JoinThread(th, NULL);
        th = LWP_THREAD_NULL;
        ws_installed_t *items = scan.items;
        int count = scan.count;
        ws_installed_t disc = scan.disc;
        if (scan.found) {
            ws_installed_t *grown = realloc(items, (count + 1) * sizeof *items);
            if (grown) {
                items = grown;
                memmove(items + 1, items, count * sizeof *items);
                items[0] = disc;
                count++;
            }
        }
        *out = items;
        *out_count = count;
        return true;
    }
}

/* What happens when a game or app is chosen in My games or the Games Shop. */
static void open_item(const ws_config_t *cfg, ws_storage_t *dev, ws_installed_t cur)
{
    if (!cur.size_bytes && !disc_item(&cur)) cur.size_bytes = storage_dir_size(cur.path);

    if (disc_item(&cur)) {
        int page = ui_game_page(&cur, true);
        int pick = page == 6 ? 1 : page == 10 ? ui_disc_detail(&cur) : 0;
        if (pick == 1 && !strcmp(cur.platform, "discgc"))
            ensure_loader(cfg, dev, "nintendont", "Nintendont");
        if (pick == 2)
            ensure_loader(cfg, dev, "usbloader_gx", "USB Loader GX");
        if (pick) {
            stats_started(cur.id, cur.name, cur.platform);
            ui_friends_announce(cfg, cur.name);
            ui_message("Starting %s...", cur.name);
            ui_message("%s", pick == 1 ? play_disc(&cur, dev) : open_gx(dev));
            ui_wait_button();
        }
        return;
    }
    int act = 10;
    if (cur.id[0]) {
        act = ui_game_page(&cur, false);
        if (!act) return;
    }
    if (act == 10) act = ui_installed_detail(&cur, cfg->desktop);
    if (!cfg->server[0] && act != 6 && act != 7 && act != 3 && act != 0) {
        ui_message("This action requires a server connection.");
        ui_wait_button();
    } else if (act == 8) {
        if (!copy_disc(cfg->server, &cur))
            ui_wait_button();
        else if (confirm_remove_copy(&cur)) {
            int rc = storage_delete_dir(dev, cur.path);
            ui_message("%s", rc ? "Could not remove local game."
                                : "Game archived. Local saves kept.");
            ui_wait_button();
        }
    } else if (act == 7) {
        ensure_loader(cfg, dev, "usbloader_gx", "USB Loader GX");
        ui_message("Opening USB Loader GX...");
        ui_message("%s", open_gx(dev));
        ui_wait_button();
    } else if (act == 6) {
        play_item(cfg, dev, cur);
    } else if (act == 1 && cur.id[0]) {
        ui_message("Updating cover...");
        if (!install_cover(cfg->server, dev, cur.id, cfg->desktop))
            ui_message("Cover updated for %s.", cur.id);
        else
            ui_message("Cover unavailable. Check sharing and GameTDB.");
        ui_wait_button();
    } else if (act == 2 && cur.id[0]) {
        char dest[256], url[256];
        storage_cheats_path(dev, cur.id, dest, sizeof(dest));
        snprintf(url, sizeof(url), "%s/api/v1/cheats/%s.txt", cfg->server, cur.id);
        ui_message("Downloading cheat codes...");
        if (http_download(url, dest, 0, 0, NULL, NULL) == 0)
            ui_message("Cheats saved to %s", dest);
        else
            ui_message("No cheat codes found for %s.", cur.id);
        ui_wait_button();
    } else if (act == 4 || act == 5) {
        manage_save(cfg->server, dev, &cur, act == 5);
        ui_wait_button();
    } else if (act == 3) {
        ui_message("Deleting %s...", cur.name);
        if (storage_delete_dir(dev, cur.path) == 0)
            ui_message("Deleted.");
        else
            ui_message("Delete failed.");
        ui_wait_button();
    }
}

/* ---- Home: continue playing, friends and updates ------------------------------------ */

static ws_home_t home;
static ws_friends_status_t home_slots[2];
static volatile bool home_active, bg_busy, bg_stop;
static volatile bool bg_kick; /* ask for a fresh friends summary now */
static char self_root[16] = "sd:/";

static void *home_job(void *arg)
{
    (void)arg;
    bool checked = false;
    int slot = 0;
    u64 next = 0;
    while (!bg_stop) {
        if (!home_active) { usleep(100000); continue; }
        bg_busy = true;
        if (!net_ready) {
            bg_net_trying = true;
            net_ready = http_init() == 0;
            bg_net_trying = false;
        }
        if (net_ready && home_active && !checked) {
            char v[24];
            unsigned size;
            if (update_check(v, sizeof v, &size)) snprintf((char *)home.update, sizeof home.update, "%s", v);
            checked = true;
        }
        if (net_ready && home_active && home.profile && (bg_kick || gettime() >= next)) {
            bg_kick = false;
            int rc = ui_friends_status(&home_slots[slot]);
            /* Keep the last good news on screen when one request fails, and retry soon. */
            if (rc == 0 || !home.friends || home_slots[slot].taken) {
                home.friends = &home_slots[slot];
                slot ^= 1;
            }
            next = gettime() + secs_to_ticks(rc == 0 ? 25 : 5);
        }
        bg_busy = false;
        for (int i = 0; i < 5 && home_active && !bg_kick; i++) usleep(100000);
    }
    return NULL;
}

/* Stop asking for news while away from the home screen. A request already under way
   finishes on its own: http.c lets the two threads take turns. */
static void home_pause(void)
{
    home_active = false;
}

static void home_start(const ws_config_t *cfg, ws_storage_t *dev)
{
    static u8 stack[64 * 1024] ATTRIBUTE_ALIGN(32);
    static lwp_t th = LWP_THREAD_NULL;
    home.profile = ui_profile_ready(cfg);
    home.last = stats_latest();
    covers_open(dev->root);
    if (th == LWP_THREAD_NULL && LWP_CreateThread(&th, home_job, NULL, stack, sizeof stack, 20) < 0)
        th = LWP_THREAD_NULL;
    home_active = true;
}

/* With the Wii Store channel installed, offer once to come back here after Wii games. */
static void ask_return_to(void)
{
    if (!ws_channel_installed() || gx_return_state() != 0) return;
    char path[64], answer[8] = "";
    snprintf(path, sizeof path, "%sapps/wii-store/return.txt", self_root);
    FILE *f = fopen(path, "r");
    if (f) {
        if (!fgets(answer, sizeof answer, f)) answer[0] = 0;
        fclose(f);
    }
    if (!strncmp(answer, "no", 2)) return;
    bool yes = !strncmp(answer, "yes", 3);
    if (!yes) {
        ui_message("Come back to Wii Store after the game?\n\nWhen you leave a Wii game, USB Loader GX\nwill start the Wii Store channel.\n\nA: yes   B: no, go to the Wii Menu");
        yes = ui_wait_button() == BTN_A;
        if ((f = fopen(path, "w"))) {
            fputs(yes ? "yes\n" : "no\n", f);
            fclose(f);
        }
    }
    if (yes && !gx_set_return(true)) {
        ui_message("Could not change the USB Loader GX settings.\nThe game starts as usual.");
        ui_wait_button();
    }
}

/* Starts a game straight away, the same way the game page's Play does. */
static void play_item(const ws_config_t *cfg, ws_storage_t *dev, ws_installed_t cur)
{
    if (disc_item(&cur)) {
        if (!strcmp(cur.platform, "discgc")) ensure_loader(cfg, dev, "nintendont", "Nintendont");
        stats_started(cur.id, cur.name, cur.platform);
        ui_friends_announce(cfg, cur.name);
        ui_message("Starting %s...", cur.name);
        ui_message("%s", play_disc(&cur, dev));
        ui_wait_button();
        return;
    }
    if (!strcmp(cur.platform, "wii")) {
        ensure_loader(cfg, dev, "usbloader_gx", "USB Loader GX");
        ask_return_to();
    } else if (!strcmp(cur.platform, "gamecube")) ensure_loader(cfg, dev, "nintendont", "Nintendont");
    if (cur.id[0]) {
        stats_started(cur.id, cur.name, cur.platform);
        ui_friends_announce(cfg, cur.name);
    }
    ui_message("Starting %s...", cur.name);
    ui_message("%s", play_installed(&cur, dev));
    ui_wait_button();
}

static void continue_playing(const ws_config_t *cfg, ws_storage_t *dev, const ws_stat_t *last)
{
    ws_installed_t *items;
    int count;
    if (!load_library(dev, "Continue playing", &items, &count)) return;
    int found = -1;
    for (int i = 0; i < count && found < 0; i++)
        if (!strcmp(items[i].id, last->id)) found = i;
    if (found < 0) {
        free(items);
        ui_message("%s is not on %s\nor in the disc drive.", last->title[0] ? last->title : last->id, dev->name);
        ui_wait_button();
        return;
    }
    ws_installed_t cur = items[found];
    free(items);
    play_item(cfg, dev, cur);
}

static void run_update(void)
{
    char v[24];
    snprintf(v, sizeof v, "%s", (const char *)home.update);
    ui_message("Wii Store %s is available. You have %s.\n\nA: update now   B: later", v, WS_VERSION);
    if (ui_wait_button() != BTN_A) return;
    if (!ensure_net()) return;
    char again[24];
    unsigned size = 0;
    if (!update_check(again, sizeof again, &size)) {
        ui_message("The update is not reachable right now.\nTry again later.");
        ui_wait_button();
        return;
    }
    int rc = update_install(self_root, size, ui_progress, (void *)"Updating Wii Store");
    if (rc) {
        ui_message(rc == -2 ? "Update cancelled. Nothing was changed."
                            : "The update failed. Nothing was changed.\nTry again later.");
        ui_wait_button();
        return;
    }
    home.update[0] = 0;
    ui_message("Wii Store %s is installed.\n\nPress A to restart it now.", again);
    ui_wait_button();
    char path[64];
    snprintf(path, sizeof path, "%sapps/wii-store/boot.dol", self_root);
    ui_message("%s", play_restart(path));
    ui_wait_button();
}

static void run_installed(const ws_config_t *cfg, ws_storage_t *dev)
{
    int sel = 0;
    for (;;) {
        ws_installed_t *items;
        int count;
        if (!load_library(dev, "My games", &items, &count)) break;
        int idx = ui_installed_list(items, count, sel, dev);
        if (idx < 0) {
            free(items);
            break;
        }
        sel = idx;
        ws_installed_t cur = items[idx];
        free(items);
        open_item(cfg, dev, cur);
    }
}

int main(int argc, char **argv)
{
    ui_init();
    dbg_init(argc, argv);
    if (argc > 0 && argv[0] && !strncmp(argv[0], "usb:/", 5)) strcpy(self_root, "usb:/");
    ui_splash("Starting Wii Store", 0, 70);
    music_start();
    ui_splash("Checking SD and USB", 70, 110);

    ws_storage_t devs[DEV_COUNT];
    if (storage_init(devs) == 0) {
        ui_message("No FAT32 SD card or USB drive found.");
        ui_wait_button();
        music_stop();
        return 0;
    }

    stats_init();
    ws_config_t cfg;
    bool online = config_load(&cfg, WS_CONFIG_PATH) == 0 && cfg.server[0];
    if (!online)
        online = config_load(&cfg, WS_USB_CONFIG_PATH) == 0 && cfg.server[0];
    if (online) {
        ui_splash("Connecting to your library", 110, 140);
        online = http_init() == 0;
    }
    if (!online) {
        cfg.server[0] = 0;
    } else if (cfg.desktop)
        stats_sync(cfg.server);

    for (;;) {
        for (int i = 0; i < DEV_COUNT; i++)
            storage_refresh_free(&devs[i]);
        int d = ui_select_device(devs);
        if (d < 0)
            break;
        ws_storage_t *dev = &devs[d];
        if (!online) {
            const char *opts[] = {"Games Shop", "My games", "Open Shop Channel", "Friends",
                                  "Connect a computer", "Storage"};
            int k;
            bool paired = false;
            static int home_sel = 0;
            for (;;) {
                home_start(&cfg, dev);
                k = ui_home(dev, opts, 6, &home, &home_sel);
                home_pause();
                if (k == 5) k = -2;
                if (k < 0) break;
                if (k == 10) { continue_playing(&cfg, dev, home.last); continue; }
                if (k == 12) { run_update(); continue; }
                if (k == 13) {
                    ui_profile(dev, !home.profile);
                    bg_kick = true;
                    continue;
                }
                if (k == 11) k = 3;
                if (k == 3) bg_kick = true;
                if (k == 4) {
                    if ((paired = pair_computer(&cfg, dev))) break;
                    continue;
                }
                if (k == 0) {
                    run_games_shop(&cfg, dev);
                    continue;
                }
                k--;
                if (k == 0) {
                    run_installed(&cfg, dev);
                    continue;
                }
                ensure_net();
                if (net_ready && k == 1)
                    run_homebrew(&cfg, dev);
                else if (net_ready)
                    ui_friends(&cfg, dev);
                else {
                    ui_message("No network. Check the Wii Internet settings.");
                    ui_wait_button();
                }
            }
            if (paired) {
                online = true;
                if (cfg.desktop) stats_sync(cfg.server);
                continue;
            }
            if (k == -1)
                goto out;
            continue;
        }

        for (;;) {
            int mode = ui_select_mode(dev, cfg.desktop);
            if (mode == -2)
                break;
            if (mode < 0)
                goto out;
            if (mode == 5)
                continue;
            if (mode == 6)
                ui_friends(&cfg, dev);
            else if (mode == 4)
                run_online(&cfg, dev);
            else if (mode == 0)
                run_games(&cfg, dev);
            else if (mode == 1)
                run_queue(&cfg, dev);
            else if (mode == 2)
                run_homebrew(&cfg, dev);
            else
                run_installed(&cfg, dev);
        }
    }

out:
    home_pause();
    bg_stop = true;
    for (int i = 0; bg_busy && i < 300; i++) VIDEO_WaitVSync();
    music_stop();
    artwork_shutdown();
    storage_shutdown();
    return 0;
}
