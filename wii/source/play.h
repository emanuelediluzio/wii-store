#ifndef WS_PLAY_H
#define WS_PLAY_H
#include "storage.h"
void gx_profile(const char *,char *,int);
bool gx_set_server(const char *id,int mode);
const char *open_gx(const ws_storage_t *);
/* Successful launches never return. */
const char *play_installed(const ws_installed_t *game, const ws_storage_t *dev);
const char *play_disc(const ws_installed_t *disc, const ws_storage_t *dev);
#endif
