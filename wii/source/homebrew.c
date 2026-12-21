#include <stddef.h>
#include "homebrew.h"

int homebrew_fetch(const char *server, ws_homebrew_t **out, int *count)
{
    (void)server;
    *out = NULL;
    *count = 0;
    return -1; /* TODO, vedi homebrew.h */
}

int homebrew_install(const char *server, const ws_homebrew_t *hb, const char *root)
{
    (void)server; (void)hb; (void)root;
    return -1; /* TODO, vedi homebrew.h */
}
