#pragma once
#include <gccore.h>
#include <stdbool.h>

/* Box covers for My games: read from <root>apps/wii-store/covers (or USB Loader GX's
   images folder), otherwise downloaded once from GameTDB and kept there. */
#define COVER_W 160
#define COVER_H 224

void covers_open(const char *root);
/* The cover texture of a game ID, or NULL while it loads or when none exists. */
GXTexObj *box_cover(const char *id);
void covers_close(void);
