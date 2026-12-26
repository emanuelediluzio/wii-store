#pragma once
#include "config.h"
#include "storage.h"

/* Mods page of a game: choose a mod from the open list, let the computer build a copy of
   the game with it, and save the copy on SD or USB. The original is never changed. */
void run_mods(const ws_config_t *cfg, ws_storage_t *devs, ws_storage_t *dev, const ws_installed_t *game);
