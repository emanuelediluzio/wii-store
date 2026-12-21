#ifndef WS_HOMEBREW_H
#define WS_HOMEBREW_H

/*
 * Sezione "Homebrew" dello store: pacchetti dell'Open Shop Channel.
 *
 * TODO (tutto da fare):
 *  - L'API dell'Open Shop Channel è in HTTPS; la Wii non ha TLS comodo.
 *    Soluzione suggerita: il server di casa fa da proxy/cache
 *    (es. GET /api/v1/homebrew e /api/v1/homebrew/<nome>.zip) e la Wii
 *    parla solo HTTP in LAN, come per i giochi.
 *  - Endpoint e formato dell'API OSC: da verificare sulla documentazione
 *    ufficiale prima di implementare.
 *  - Installazione: estrarre lo zip in <root>apps/<nome>/ (serve un
 *    decompressore: miniz o zlib + parser zip minimo).
 */

typedef struct {
    char name[32];
    char display_name[64];
    char version[16];
    char short_desc[128];
} ws_homebrew_t;

int homebrew_fetch(const char *server, ws_homebrew_t **out, int *count);
int homebrew_install(const char *server, const ws_homebrew_t *hb, const char *root);

#endif
