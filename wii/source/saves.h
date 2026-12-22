#pragma once
#include "storage.h"

void manage_save(const char *server, const ws_storage_t *dev,
                 const ws_installed_t *game, bool restore);
bool copy_disc(const char *server,const ws_installed_t *game);
