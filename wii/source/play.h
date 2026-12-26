#ifndef WS_PLAY_H
#define WS_PLAY_H
#include "storage.h"
void gx_profile(const char *,char *,int);
bool gx_set_server(const char *id,int mode);
bool gx_set_ios(const char *id,int ios,int autoios);
void gx_get_ios(const char *id,int *ios,int *autoios);
const char *open_gx(const ws_storage_t *);
/* Successful launches never return. */
const char *play_installed(const ws_installed_t *game, const ws_storage_t *dev);
const char *play_disc(const ws_installed_t *disc, const ws_storage_t *dev);
/* Starts another copy of Wii Store (after an update). */
const char *play_restart(const char *path);
/* The Wii Store channel and USB Loader GX's "Return to" setting. */
bool ws_channel_installed(void);
int gx_return_state(void);   /* 1 returns to Wii Store, 0 not, -1 no GX */
bool gx_set_return(bool on);
#endif
