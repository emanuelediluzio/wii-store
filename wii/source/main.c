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
#include "play.h"
#include "ws_json.h"
#include <unistd.h>

static const char *result_text(ws_install_result_t r)
{
    switch (r) {
    case INST_OK:              return "Installed! Choose Play in Manage installed.";
    case INST_NO_SPACE:        return "Not enough free space on target drive.";
    case INST_SERVER_ERROR:    return "Server is not responding.";
    case INST_PREPARE_FAILED:  return "Server failed to prepare the game.";
    case INST_DOWNLOAD_FAILED: return "Download interrupted: retry to resume.";
    case INST_CANCELLED:       return "Cancelled. Retry anytime to resume.";
    }
    return "?";
}

static void run_games(const ws_config_t *cfg, ws_storage_t *dev)
{
    char query[64] = "";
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
                    if (cat.games[i].directory == previous) sel = i;
                previous = 0;
            }
        }
        const char *preview = cfg->desktop ? cfg->server : NULL;
        int g = ui_game_list(&cat, sel, dev, query, cat_filter, preview);
        if (g == -1) break;
        if (g == -2) {
            if (query[0] || cat_filter[0]) {
                query[0] = cat_filter[0] = 0;
                cat_idx = -1;
            } else if (folder > 0) { previous = folder; folder = cat.parent; }
            else break;
            reload = true;
            continue;
        }
        if (g == -3) {
            reload = ui_input_text("Search this folder and subfolders", query, sizeof(query));
            continue;
        }
        if (g == -4 || g == -5) {
            if (cat.cat_count) {
                if (g == -5) cat_idx = cat_idx + 1 >= cat.cat_count ? -1 : cat_idx + 1;
                else cat_idx = cat_idx < 0 ? cat.cat_count - 1 : cat_idx - 1;
                snprintf(cat_filter, sizeof(cat_filter), "%s", cat_idx < 0 ? "" : cat.categories[cat_idx]);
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
        if (!ui_game_detail(game, dev, installed, preview)) continue;

        ws_install_result_t r = install_game(cfg->server, game, dev, ui_progress, NULL);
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
    strcpy(game.platform, "wii");
    for (;;) {
        if (http_get(url, &r) || r.status != 200) {
            http_response_free(&r);
            ui_message("Lost contact with the desktop app.");
            return;
        }
        ws_json_val_t *root = ws_json_parse(r.body);
        http_response_free(&r);
        if (!root) { ui_message("Invalid server response."); return; }
        bool running = ws_json_u64(root, "running", 0);
        const char *message = ws_json_str(root, "message", "Unknown error");
        snprintf(game.id, sizeof game.id, "%s", ws_json_str(root, "id", ""));
        ui_message("%s\n%s\n%s", game.title, message, running ? "B   Cancel" : "");
        ws_json_free(root);
        if (!running) break;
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
    if (strlen(game.id) != 6) return;
    if (storage_game_installed(dev, game.id) && !ui_game_detail(&game, dev, true, server)) {
        ui_message("Kept existing installation.");
        return;
    }
    ui_message("%s", result_text(install_game(server, &game, dev, ui_progress, NULL)));
}

static void run_online(const ws_config_t *cfg, ws_storage_t *dev)
{
    unsigned page = 1;
    char query[64] = "";
    for (;;) {
        ws_hb_catalog_t rows = {0};
        ui_message("Loading Roms Games...");
        int rc = online_fetch(cfg->server, page, query, &rows);
        if (rc || !rows.count) {
            homebrew_free(&rows);
            ui_message(rc == -2 ? "Enable Roms Games before starting desktop sharing." :
                       rc ? "Check the connection and update the desktop app." : "No results on this page.");
            ui_wait_button();
            if (rc) return;
            if (page > 1) page--;
            else if (*query) *query = 0;
            else return;
            continue;
        }
        int sel = 0;
        for (;;) {
            int k = ui_online_list(&rows, sel, dev, page);
            if (k == -1 || k == -2) { homebrew_free(&rows); return; }
            if (k == -3) {
                if (!ui_input_text("Search Roms Games", query, sizeof query)) continue;
                page = 1;
                break;
            }
            if (k == -4 || k == -5) {
                if (k == -4 && page > 1) page--;
                if (k == -5 && page < 100) page++;
                break;
            }
            if (k < 0 || k >= rows.count) continue;
            sel = k;
            if (!ui_online_confirm(rows.apps[k].display_name, dev)) continue;
            online_install(cfg->server, &rows.apps[k], dev);
            ui_wait_button();
        }
        homebrew_free(&rows);
    }
}

static void run_homebrew(const ws_config_t *cfg, ws_storage_t *dev)
{
    char query[64] = "";
    char cat_filter[32] = "";
    int cat_idx = -1;
    int sel = 0;

    ws_hb_catalog_t hb;
    ui_message("Loading Open Shop Channel via %s ...", cfg->server);
    if (homebrew_fetch(cfg->server, query, cat_filter, &hb) != 0) {
        ui_message("Failed to load Open Shop Channel catalog.");
        ui_wait_button();
        return;
    }

    for (;;) {
        int a = ui_hb_list(&hb, sel, dev, query, cat_filter);
        if (a == -1 || a == -2) break;
        if (a == -3) {
            if (ui_input_text("Search homebrew", query, sizeof(query))) {
                homebrew_free(&hb);
                homebrew_fetch(cfg->server, query, cat_filter, &hb);
                sel = 0;
            }
            continue;
        }
        if (a == -4 || a == -5) {
            if (hb.cat_count > 0) {
                if (a == -5) cat_idx = (cat_idx + 2 > hb.cat_count) ? -1 : cat_idx + 1;
                else         cat_idx = (cat_idx < 0) ? hb.cat_count - 1 : cat_idx - 1;
                if (cat_idx >= 0) snprintf(cat_filter, sizeof(cat_filter), "%s", hb.categories[cat_idx]);
                else cat_filter[0] = '\0';
                homebrew_free(&hb);
                homebrew_fetch(cfg->server, query, cat_filter, &hb);
                sel = 0;
            }
            continue;
        }

        sel = a;
        const ws_homebrew_t *app = &hb.apps[a];
        if (!ui_hb_detail(app, dev)) continue;

        int rc = homebrew_install(cfg->server, app, dev->root, ui_progress, NULL);
        if (rc == 0)
            ui_message("\n\nInstalled to %sapps/%s/!\n\nPress any button.", dev->root, app->name);
        else if (rc == -2)
            ui_message("\n\nCancelled.\n\nPress any button.");
        else
            ui_message("\n\nHomebrew install failed.\n\nPress any button.");
        ui_wait_button();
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
        if (r == INST_OK) catalog_dequeue(cfg->server, g->id);
        if (r == INST_CANCELLED) break;
    }
    catalog_free(&q);
    ui_message("\nDone. Press any button.");
    ui_wait_button();
}

static void run_installed(const ws_config_t *cfg, ws_storage_t *dev)
{
    int sel = 0;
    for (;;) {
        ws_installed_t *items = NULL;
        int count = 0;
        storage_list_installed(dev, &items, &count);

        int idx = ui_installed_list(items, count, sel, dev);
        if (idx < 0) {
            free(items);
            break;
        }
        sel = idx;
        ws_installed_t cur = items[idx];
        free(items);

        int act = ui_installed_detail(&cur, cfg->desktop);
        if (!cfg->server[0] && act != 6 && act != 3 && act != 0) {
            ui_message("This action requires a server connection.");
            ui_wait_button();
        } else if (act == 6) {
            ui_message("Starting %s...", cur.name);
            ui_message("%s", play_installed(&cur, dev));
            ui_wait_button();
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
}

int main(void)
{
    ui_init();

    ws_storage_t devs[DEV_COUNT];
    if (storage_init(devs) == 0) {
        ui_message("No FAT32 SD card or USB drive found.");
        ui_wait_button();
        return 0;
    }

    ws_config_t cfg;
    bool online = config_load(&cfg, WS_CONFIG_PATH) == 0 && cfg.server[0];
    if (!online) online = config_load(&cfg, WS_USB_CONFIG_PATH) == 0 && cfg.server[0];
    if (online) {
        ui_message("Connecting to network...");
        online = http_init() == 0;
    }
    if (!online) {
        cfg.server[0] = 0;
        ui_message("Offline. Play installed games or check config.ini and Wi-Fi.");
        ui_wait_button();
    }

    for (;;) {
        int d = ui_select_device(devs);
        if (d < 0) break;
        ws_storage_t *dev = &devs[d];
        if (!online) {
            run_installed(&cfg, dev);
            continue;
        }

        for (;;) {
            int mode = ui_select_mode(dev, cfg.desktop);
            if (mode == -2) break;
            if (mode < 0) goto out;
            if (mode == 5) continue;
            if (mode == 4)      run_online(&cfg, dev);
            else if (mode == 0)      run_games(&cfg, dev);
            else if (mode == 1) run_queue(&cfg, dev);
            else if (mode == 2) run_homebrew(&cfg, dev);
            else                run_installed(&cfg, dev);
        }
    }

out:
    artwork_shutdown();
    storage_shutdown();
    return 0;
}
