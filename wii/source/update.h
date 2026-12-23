#pragma once
#include <stdbool.h>
#include "http.h"

/* Wii Store updates from GitHub releases, through the friends service (plain HTTP). */
/* Asks for the latest version: true and fills version/size when it is newer than this one. */
bool update_check(char *version, int n, unsigned *size);
/* Downloads the release ZIP and replaces apps/wii-store under root, boot.dol last.
   0 ok, -2 cancelled, -1 failed (the running version stays intact). */
int update_install(const char *root, unsigned size, http_progress_cb cb, void *user);
