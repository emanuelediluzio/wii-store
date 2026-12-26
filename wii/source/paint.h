#pragma once
#include "ui.h"
#include <gccore.h>

#define INK 0x143458ff
#define MUTED 0x466787ff
#define BLUE 0x006bc8ff
#define AQUA 0x00bcecff
#define WHITE 0xffffffff
#define RED 0xba384dff

void paint_init(void);
void present(void);
void pointer_read(void);
bool pointing(void);
bool hit(float x, float y, float w, float h);
void pointer_hide(void);
void box(float x, float y, float w, float h, float r, u32 color);
void panel(float x, float y, float w, float h, float r, bool active);
void game_title(const char *title);
void label(float x, float y, float size, u32 color, const char *s, float limit);
void center(float x, float y, float size, u32 color, const char *s, float limit);
void background(const char *title, const ws_storage_t *dev);
void picture(GXTexObj *tex, float x, float y, float w, float h, u32 tint);
void texture(GXTexObj *tex, void *data, int w, int h, int format);
void badge(float x, float y, const char *key, const char *text);
void folder_icon(float x, float y, float scale);
extern unsigned ticks;
float text_width(const char *s, float size);
void store_logo(float x, float y, float size);

/* 3D cover flow drawing: wrap the scene_* calls in scene_begin / scene_end. */
void scene_begin(void);
void scene_end(void);
void scene_box(GXTexObj *front, GXTexObj *print, float sx, float sy, float dz, float yaw, float w, float h,
               float depth, u32 spine, u32 blank, float light);
void scene_disc(float sx, float sy, float dz, float yaw, float out, float turn, float radius);
