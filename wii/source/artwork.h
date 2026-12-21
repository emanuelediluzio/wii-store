#pragma once
#include "paint.h"

GXTexObj *artwork(const char *server, const char *id);
void artwork_reset(const char *id);
void artwork_shutdown(void);
