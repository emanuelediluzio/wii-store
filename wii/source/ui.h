#ifndef WS_UI_H
#define WS_UI_H

#include <stdint.h>
#include "catalog.h"
#include "storage.h"

/*
 * Interfaccia. Questa prima versione usa la console testuale di libogc
 * per essere semplice da far funzionare.
 * TODO: versione grafica con GRRLIB: griglia di copertine, scheda gioco,
 *       barra di avanzamento, puntatore del Wiimote (WPAD_IR).
 */

typedef enum { BTN_NONE, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,
               BTN_A, BTN_B, BTN_HOME, BTN_PLUS, BTN_MINUS } ws_button_t;

void        ui_init(void);
ws_button_t ui_wait_button(void);       /* blocca finché non premi qualcosa */
ws_button_t ui_poll_button(void);       /* non bloccante */
void        ui_message(const char *fmt, ...);

/* Ritorna l'indice della periferica scelta, -1 se annullato. */
int  ui_select_device(ws_storage_t devs[DEV_COUNT]);
/* Ritorna l'indice del gioco scelto, -1 per uscire. */
int  ui_game_list(const ws_catalog_t *cat, int selected,
                  const ws_storage_t *dev);
/* Scheda gioco: true se l'utente conferma l'installazione. */
bool ui_game_detail(const ws_game_t *g, const ws_storage_t *dev, bool installed);
/* Callback di avanzamento per http_download (B = annulla). */
int  ui_progress(uint64_t done, uint64_t total, void *user);

#endif
