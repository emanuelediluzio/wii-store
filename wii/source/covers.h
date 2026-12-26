#pragma once
#include <gccore.h>
#include <stdbool.h>
#include "storage.h"

/* Box covers for My games: read from <root>apps/wii-store/covers (or USB Loader GX's
   images folder), otherwise downloaded once from GameTDB and kept there. */
#define COVER_W 240
#define COVER_H 336
#define SPINE_W 24 /* as tall as the cover */
#define ICON_W 128
#define ICON_H 48

void covers_open(const char *root);
/* Fetches the covers of these games in the background, so they are there when needed. */
void covers_prepare(const ws_installed_t *items, int count);
/* The cover texture of a game ID, or NULL while it loads or when none exists. */
GXTexObj *box_cover(const char *id);
/* The spine of the same box, ready together with its cover. */
GXTexObj *box_spine(const char *id);
/* The colour of its plastic case: red for games sold in a red one, or else `usual`. */
u32 box_case(const char *id, u32 usual);
/* An Open Shop Channel app icon (128x48), downloaded once and cached like covers. */
GXTexObj *app_icon(const char *slug);
void covers_close(void);
