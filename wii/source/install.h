#ifndef WS_INSTALL_H
#define WS_INSTALL_H

#include "catalog.h"
#include "storage.h"
#include "http.h"

typedef enum {
    INST_OK = 0,
    INST_NO_SPACE,
    INST_SERVER_ERROR,
    INST_PREPARE_FAILED,
    INST_DOWNLOAD_FAILED,
    INST_CANCELLED,
} ws_install_result_t;

/*
 * Installa un gioco sulla periferica:
 *   1. se sul server non è pronto: catalog_prepare() e attesa (poll ogni 2 s
 *      di catalog_fetch_detail finché ST_READY / ST_ERROR);
 *   2. controllo spazio libero (somma delle parti + margine);
 *   3. crea <root>wbfs/<Titolo> [ID]/;
 *   4. per ogni parte scarica in "<nome>.part", riprendendo se esiste già,
 *      poi rename() al nome finale. L'ultima parte rinominata è <ID>.wbfs,
 *      così un'installazione a metà non viene vista da USB Loader GX.
 */
ws_install_result_t install_game(const char *server, ws_game_t *g,
                                 ws_storage_t *dev,
                                 http_progress_cb cb, void *user);

ws_install_result_t install_interactive(const char *,ws_game_t *,ws_storage_t *);
int install_cover(const char *server, const ws_storage_t *dev,
                  const char *id, bool refresh);

#endif
