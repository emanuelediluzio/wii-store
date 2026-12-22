#pragma once
#include <stdbool.h>
void music_start(void);
void music_stop(void);
bool music_toggle(void);
bool music_enabled(void);
void ui_sound(int sound);
enum { SOUND_FOCUS, SOUND_ACCEPT, SOUND_BACK };

bool music_file(const char *path);
void music_effects(void);
