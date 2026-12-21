/*
 * wii-store — installa i giochi della tua libreria di casa sulla periferica
 * della Wii, nel formato di USB Loader GX. Vedi store/README.md.
 */
#include <stdio.h>
#include <stdlib.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "config.h"
#include "http.h"
#include "storage.h"
#include "catalog.h"
#include "install.h"
#include "ui.h"

static const char *result_text(ws_install_result_t r)
{
    switch (r) {
    case INST_OK:              return "Installato. Lo trovi in USB Loader GX.";
    case INST_NO_SPACE:        return "Spazio insufficiente sulla periferica.";
    case INST_SERVER_ERROR:    return "Il server non risponde.";
    case INST_PREPARE_FAILED:  return "Il server non è riuscito a preparare il gioco.";
    case INST_DOWNLOAD_FAILED: return "Download interrotto: riprova, riprende da dove era.";
    case INST_CANCELLED:       return "Annullato. Riprova per riprendere.";
    }
    return "?";
}

int main(void)
{
    ui_init();

    ws_storage_t devs[DEV_COUNT];
    if (storage_init(devs) == 0) {
        ui_message("Nessuna SD o periferica USB FAT32 trovata.");
        ui_wait_button();
        return 0;
    }

    ws_config_t cfg;
    if (config_load(&cfg, WS_CONFIG_PATH) != 0 || cfg.server[0] == '\0') {
        ui_message("Manca %s (vedi config.example.ini).", WS_CONFIG_PATH);
        ui_wait_button();
        goto out;
    }

    ui_message("Connessione alla rete...");
    if (http_init() != 0) {
        ui_message("Rete non disponibile.");
        ui_wait_button();
        goto out;
    }

    ws_catalog_t cat;
    ui_message("Carico la libreria da %s ...", cfg.server);
    if (catalog_fetch(cfg.server, &cat) != 0) {
        ui_message("Impossibile leggere il catalogo dal server.");
        ui_wait_button();
        goto out;
    }

    for (;;) {
        int d = ui_select_device(devs);
        if (d < 0) break;
        ws_storage_t *dev = &devs[d];

        int sel = 0;
        for (;;) {
            int g = ui_game_list(&cat, sel, dev);
            if (g == -2) break;          /* cambia periferica */
            if (g < 0) goto done;        /* HOME */
            sel = g;

            ws_game_t *game = &cat.games[g];
            bool installed = storage_game_installed(dev, game->id);
            if (!ui_game_detail(game, dev, installed)) continue;

            ws_install_result_t r = install_game(cfg.server, game, dev, ui_progress, NULL);
            ui_message("\n\n%s\n\nPremi un tasto.", result_text(r));
            ui_wait_button();
        }
    }

done:
    catalog_free(&cat);
out:
    storage_shutdown();
    /* TODO: tornare all'Homebrew Channel o, se HOME tenuto premuto, al menu Wii. */
    return 0;
}
