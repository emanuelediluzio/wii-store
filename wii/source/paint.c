#include "paint.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wiiuse/wpad.h>

#define SAFE_X 0.f
#define SAFE_Y 20.9f

__asm__(".pushsection .rodata\n.balign 32\n.global atlas\natlas:\n.incbin "
        "\"../assets/nunito.ia4\"\n.popsection");
extern unsigned char atlas[];
static GXTexObj font;
static void *buffers[2];
static int back;
static u8 fifo[256 * 1024] ATTRIBUTE_ALIGN(32);
unsigned ticks;

void texture(GXTexObj *tex, void *data, int w, int h, int format)
{
    DCFlushRange(data, w * h * (format == GX_TF_IA4 ? 1 : 2));
    GX_InitTexObj(tex, data, w, h, format, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(tex, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_InvalidateTexAll();
}

void paint_init(void)
{
    VIDEO_Init();
    GXRModeObj *m = VIDEO_GetPreferredMode(NULL);
    /* A little wider than 640 so the black edges of the 720-pixel TV line fall into the
       TV's overscan, without stretching the picture visibly (720 looked too wide). */
    m->viWidth = 680;
    m->viXOrigin = (VI_MAX_WIDTH_NTSC - 680) / 2;
    for (int i = 0; i < 2; i++) {
        buffers[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(m));
        VIDEO_ClearFrameBuffer(m, buffers[i], COLOR_BLACK);
    }
    VIDEO_Configure(m);
    VIDEO_SetNextFramebuffer(buffers[1]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (m->viTVMode & VI_NON_INTERLACE)
        VIDEO_WaitVSync();

    GX_Init(fifo, sizeof(fifo));
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetViewport(0, 0, m->fbWidth, m->efbHeight, 0, 1);
    GX_SetScissor(0, 0, m->fbWidth, m->efbHeight);
    GX_SetDispCopyYScale(GX_GetYScaleFactor(m->efbHeight, m->xfbHeight));
    GX_SetDispCopySrc(0, 0, m->fbWidth, m->efbHeight);
    GX_SetDispCopyDst(m->fbWidth, m->xfbHeight);
    GX_SetCopyFilter(m->aa, m->sample_pattern, GX_FALSE, m->vfilter);
    GX_SetFieldMode(m->field_rendering, m->viHeight == 2 * m->xfbHeight);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    Mtx44 projection;
    /* Keep the 640x480 layout inside the TV safe area: shrink it 8% vertically (TVs crop top and bottom). */
    guOrtho(projection, -SAFE_Y, 480 + SAFE_Y, -SAFE_X, 640 + SAFE_X, 0, 10);
    GX_LoadProjectionMtx(projection, GX_ORTHOGRAPHIC);
    Mtx model;
    guMtxIdentity(model);
    guMtxTransApply(model, model, 0, 0, -1);
    GX_LoadPosMtxImm(model, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE,
                   GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    texture(&font, atlas, 512, 512, GX_TF_IA4);
    GX_LoadTexObj(&font, GX_TEXMAP0);
}

static inline void vertex(float x, float y, u32 c, float s, float t)
{
    GX_Position2f32(x, y);
    GX_Color1u32(c);
    GX_TexCoord2f32(s, t);
}
static inline void dot(float x, float y, u32 c) { vertex(x, y, c, 0.02f, 0.02f); }

static void quad(float x, float y, float w, float h, u32 color, float u, float v, float span)
{
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    vertex(x, y, color, u, v);
    vertex(x + w, y, color, u + span, v);
    vertex(x + w, y + h, color, u + span, v + span);
    vertex(x, y + h, color, u, v + span);
    GX_End();
}
void picture(GXTexObj *tex, float x, float y, float w, float h, u32 tint)
{
    GX_LoadTexObj(tex, GX_TEXMAP0);
    quad(x, y, w, h, tint, 0, 0, 1);
    GX_LoadTexObj(&font, GX_TEXMAP0);
}
void box(float x, float y, float w, float h, float r, u32 c)
{
    if (w <= 0 || h <= 0)
        return;
    if (r <= 0) {
        quad(x, y, w, h, c, .02f, .02f, 0);
        return;
    }
    r = fminf(r, fminf(w, h) * .5f);
    static const float arc[] = {0, .259f, .5f, .7071f, .866f, .966f, 1};
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, 30);
    dot(x + w / 2, y + h / 2, c);
    for (int i = 0; i <= 6; i++)
        dot(x + w - r + r * arc[i], y + r - r * arc[6 - i], c);
    for (int i = 0; i <= 6; i++)
        dot(x + w - r + r * arc[6 - i], y + h - r + r * arc[i], c);
    for (int i = 0; i <= 6; i++)
        dot(x + r - r * arc[i], y + h - r + r * arc[6 - i], c);
    for (int i = 0; i <= 6; i++)
        dot(x + r - r * arc[6 - i], y + r - r * arc[i], c);
    dot(x + w - r, y, c);
    GX_End();
}
void panel(float x, float y, float w, float h, float r, bool active)
{
    box(x - 1, y + 4, w + 2, h, r + 1, 0x184f8218);
    box(x, y + 2, w, h, r, 0x184f8230);
    if (active) {
        box(x - 5, y - 5, w + 10, h + 10, r + 5, 0x01bff538);
        box(x - 3, y - 3, w + 6, h + 6, r + 3, AQUA);
    }
    box(x, y, w, h, r, WHITE);
}

static unsigned glyph(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    if ((c == 194 || c == 195) && (*p & 192) == 128)
        c = ((c & 3) << 6) | (*p++ & 63);
    else if (c >= 128) {
        while ((*p & 192) == 128)
            p++;
        c = '?';
    }
    *s = (const char *)p;
    return c < 32 ? ' ' : c;
}

float text_width(const char *s, float size)
{
    int n = 0;
    while (*s)
        n += atlas[512 * 512 + glyph(&s)];
    return n * size / 24;
}

void label(float x, float y, float size, u32 color, const char *s, float limit)
{
    const float scale = size / 24;
    float end = x + limit;
    bool ellipsis = text_width(s, size) > limit;
    if (ellipsis)
        end -= text_width("...", size);
    while (*s) {
        unsigned c = glyph(&s);
        float advance = atlas[512 * 512 + c] * scale;
        if (x + advance > end + .01f)
            break;
        if (c != ' ')
            quad(x - 3 * scale, y - 4 * scale, 32 * scale, 32 * scale, color, (c % 16) / 16.f,
                 (c / 16) / 16.f, 1.f / 16);
        x += advance;
    }
    if (ellipsis && limit > size)
        label(x, y, size, color, "...", 80);
}
void center(float x, float y, float size, u32 color, const char *s, float limit)
{
    label(x - fminf(limit, text_width(s, size)) / 2, y, size, color, s, limit);
}

// Keep long disc titles legible from a couch. Prefer a word boundary,
// then reduce the type size only if two lines would still overflow.
void game_title(const char *title)
{
    char line[65];
    snprintf(line, sizeof line, "%s", title);
    for (int size = 25; size >= 17; size -= 2) {
        if (text_width(line, size) <= 282) {
            label(284, 164, size, INK, line, 282);
            return;
        }
        char *split = NULL;
        for (char *p = line; *p; p++) {
            if (*p != ' ')
                continue;
            *p = 0;
            bool fits = text_width(line, size) <= 282;
            *p = ' ';
            if (!fits)
                break;
            split = p;
        }
        if (split && (size == 17 || text_width(split + 1, size) <= 282)) {
            *split = 0;
            label(284, 153, size, INK, line, 282);
            label(284, 155 + size, size, INK, split + 1, 282);
            return;
        }
    }
    label(284, 164, 17, INK, line, 282);
}

void badge(float x, float y, const char *key, const char *text)
{
    box(x, y, 21, 21, 11, 0xd4e8f6ff);
    if (!strcmp(key, "H")) {
        /* The HOME button's house: roof as stacked bars, then the walls with a door. */
        for (int i = 0; i < 5; i++)
            box(x + 10.5f - 1.5f - i * 1.3f, y + 4 + i * 1.4f, 3 + i * 2.6f, 1.6f, 0, BLUE);
        box(x + 5.5f, y + 11, 10, 6, 0, BLUE);
        box(x + 9.3f, y + 13, 2.4f, 4, 0, 0xd4e8f6ff);
    } else
        center(x + 10.5f, y + 2, 15, BLUE, key, 20);
    label(x + 26, y + 2, 15, MUTED, text, 104);
}
void folder_icon(float x, float y, float s)
{
    box(x, y, 32 * s, 24 * s, 5 * s, 0x087dd5ff);
    box(x, y + 7 * s, 76 * s, 48 * s, 6 * s, 0x087dd5ff);
    box(x + 6 * s, y + 12 * s, 64 * s, 32 * s, 3 * s, WHITE);
    box(x, y + 17 * s, 76 * s, 42 * s, 6 * s, 0x37c4f6ff);
    box(x + 8 * s, y + 24 * s, 29 * s, 3 * s, 2 * s, 0xffffffb0);
}

void store_logo(float x, float y, float size)
{
    float unit = size / 26.f;
    for (int i = 0; i < 4; i++)
        box(x + i % 2 * 14 * unit, y + i / 2 * 14 * unit, 12 * unit, 12 * unit,
            4 * unit, i == 1 ? AQUA : BLUE);
}

void background(const char *title, const ws_storage_t *dev)
{
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    dot(-SAFE_X, -SAFE_Y, 0xf2fbffff);
    dot(640 + SAFE_X, -SAFE_Y, 0xf2fbffff);
    dot(640 + SAFE_X, 480 + SAFE_Y, 0xa0ddf8ff);
    dot(-SAFE_X, 480 + SAFE_Y, 0xa0ddf8ff);
    GX_End();
    for (int layer = 0; layer < 3; layer++) {
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT0, 82);
        for (int i = 0; i <= 40; i++) {
            float y = 315 + layer * 32 + 36 * sinf(i * .135f + layer * 1.6f + ticks * .009f);
            dot(i * 16, y, 0xffffff50);
            dot(i * 16, 480, 0xffffff14);
        }
        GX_End();
    }
    box(0, 0, 640, 63, 0, 0x4583b42c);
    box(0, 0, 640, 61, 0, WHITE);
    store_logo(27, 21, 26);
    label(62, 20, 24, INK, "Wii Store", 119);
    if (title && *title) {
        box(178, 24, 2, 20, 0, 0xd6e5f1ff);
        label(193, 23, 19, MUTED, title, 236);
    }
    if (dev) {
        char disk[48];
        snprintf(disk, sizeof disk, "%s   %.1f GiB free", dev->id == DEV_SD ? "SD" : "USB",
                 dev->free_bytes / 1073741824.);
        box(452, 19, 162, 30, 15, 0xeaf5fdff);
        box(464, 30, 8, 8, 4, 0x11ba84ff);
        center(540, 25, 15, MUTED, disk, 130);
    }
}

static float px, py;
static bool visible, tracked;
void pointer_hide(void) { visible = false; }
bool pointing(void) { return visible; }
bool hit(float x, float y, float w, float h)
{
    return visible && px >= x && px < x + w && py >= y && py < y + h;
}
void pointer_read(void)
{
    ir_t ir = {0};
    WPAD_IR(WPAD_CHAN_0, &ir);
    /* Screen position to layout position, matching the safe-area projection. */
    ir.x = -SAFE_X + ir.x * (640 + 2 * SAFE_X) / 640;
    ir.y = -SAFE_Y + ir.y * (480 + 2 * SAFE_Y) / 480;
    if (!ir.valid) {
        visible = tracked = false;
        return;
    }
    if (!tracked || fabsf(px - ir.x) + fabsf(py - ir.y) > 3) {
        visible = true;
        px = tracked ? .35f * px + .65f * ir.x : ir.x;
        py = tracked ? .35f * py + .65f * ir.y : ir.y;
    }
    tracked = true;
}

static void cursor(void)
{
    // Rounded glove with raised index finger. The tip is the IR position.
    for (int layer = 0; layer < 3; layer++) {
        float x = px + (layer == 0 ? 2 : 0), y = py + (layer == 0 ? 4 : 0), r = layer == 2 ? 0 : 2;
        u32 c = layer == 0 ? 0x0d36534d : layer == 1 ? 0x064885ff : WHITE;
        box(x - 4 - r, y - r, 8 + 2 * r, 26 + 2 * r, 5, c);
        for (int i = 0; i < 3; i++)
            box(x + 4 + i * 7 - r, y + 12 + i * 2 - r, 7 + 2 * r, 17 + 2 * r, 4, c);
        box(x - 5 - r, y + 20 - r, 30 + 2 * r, 20 + 2 * r, 10, c);
        box(x - 12 - r, y + 19 - r, 11 + 2 * r, 14 + 2 * r, 6, c);
    }
    box(px + 3, py + 14, 2, 8, 1, BLUE);
    box(px + 10, py + 16, 2, 7, 1, BLUE);
    box(px + 17, py + 18, 2, 6, 1, BLUE);
    box(px + 2, py + 33, 16, 3, 2, AQUA);
}
void present(void)
{
    if (visible)
        cursor();
    GX_CopyDisp(buffers[back], GX_FALSE);
    GX_DrawDone();
    VIDEO_SetNextFramebuffer(buffers[back]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    back ^= 1;
    ticks++;
}

/* ---- 3D scene for the cover flow. Units are layout pixels at the screen plane. ---- */
#define SCENE_D 716.8f /* distance where 480 + margins fill the 40 degree view */

void scene_begin(void)
{
    Mtx44 p;
    guPerspective(p, 40, (640 + 2 * SAFE_X) / (480 + 2 * SAFE_Y), 10, 3000);
    GX_LoadProjectionMtx(p, GX_PERSPECTIVE);
}

void scene_end(void)
{
    Mtx44 p;
    guOrtho(p, -SAFE_Y, 480 + SAFE_Y, -SAFE_X, 640 + SAFE_X, 0, 10);
    GX_LoadProjectionMtx(p, GX_ORTHOGRAPHIC);
    GX_SetCurrentMtx(GX_PNMTX0);
}

/* Places the model so (sx, sy) is a layout position at depth dz in front of the screen. */
static void place(float sx, float sy, float dz, float yaw)
{
    Mtx m, r;
    guMtxRotDeg(r, 'y', yaw);
    guMtxTrans(m, sx - 320, 240 - sy, dz - SCENE_D);
    guMtxConcat(m, r, m);
    GX_LoadPosMtxImm(m, GX_PNMTX1);
    GX_SetCurrentMtx(GX_PNMTX1);
}

static inline void v3(float x, float y, float z, u32 c, float s, float t)
{
    GX_Position3f32(x, y, z);
    GX_Color1u32(c);
    GX_TexCoord2f32(s, t);
}

static void face(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2,
                 float z2, float x3, float y3, float z3, u32 c)
{
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v3(x0, y0, z0, c, .02f, .02f);
    v3(x1, y1, z1, c, .02f, .02f);
    v3(x2, y2, z2, c, .02f, .02f);
    v3(x3, y3, z3, c, .02f, .02f);
    GX_End();
}

static u32 shade(u32 c, float k)
{
    u32 r = (c >> 24) * k, g = (c >> 16 & 255) * k, b = (c >> 8 & 255) * k;
    return r << 24 | g << 16 | b << 8 | (c & 255);
}

/* An upright strip on the side of a box at x, from depth z0 to z1. */
static void side_strip(float x, float top, float bottom, float z0, float z1, u32 c)
{
    face(x, top, z0, x, top, z1, x, bottom, z1, x, bottom, z0, c);
}

/* The foot of a side mirrored on the floor, fading out. */
static void mirror(float x, float y, float z0, float z1, float r, u32 c, float s0, float s1, float t)
{
    u32 glow = (c & 0xffffff00) | 0x58, none = c & 0xffffff00;
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v3(x, y, z0, glow, s0, s1);
    v3(x, y, z1, glow, s1, s1);
    v3(x, y - r, z1, none, s1, t);
    v3(x, y - r, z0, none, s0, t);
    GX_End();
}

/* A game box centred at (sx, sy), turned by yaw degrees, with its floor reflection. */
void scene_box(GXTexObj *front, GXTexObj *print, float sx, float sy, float dz, float yaw, float w, float h,
               float depth, u32 spine, u32 blank, float light)
{
    place(sx, sy, dz, yaw);
    float x = w / 2, y = h / 2, z = depth / 2;
    u32 side = shade(spine, .78f * light), edge = shade(spine, .9f * light);
    /* Left: the printed spine. */
    u32 sc = print ? shade(0xffffffff, .92f * light) : side;
    float s2 = print ? 0 : .02f, s3 = print ? 1 : .02f, r = h * .22f;
    if (print) GX_LoadTexObj(print, GX_TEXMAP0);
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v3(-x, y, -z, sc, s2, s2);
    v3(-x, y, z, sc, s3, s2);
    v3(-x, -y, z, sc, s3, s3);
    v3(-x, -y, -z, sc, s2, s3);
    GX_End();
    if (yaw > 0) mirror(-x, -y - 3, -z, z, r, sc, s2, s3, print ? .78f : .02f);
    if (print) GX_LoadTexObj(&font, GX_TEXMAP0);
    /* Right: where the case opens. Two plastic halves, the gap between them and the thumb notch. */
    u32 shell = shade(spine, .9f * light), lip = shade(spine, .97f * light);
    u32 gap = shade(spine, .5f * light), notch = shade(spine, .74f * light);
    side_strip(x, y, -y, -z, z, shell);
    side_strip(x, y, -y, z * .72f, z, lip);
    side_strip(x, y, -y, -z, -z * .72f, lip);
    side_strip(x, h * .09f, -h * .09f, -z * .5f, z * .5f, notch);
    side_strip(x, y, -y, -z * .07f, z * .07f, gap);
    if (yaw < 0) mirror(x, -y - 3, z, -z, r, shell, .02f, .02f, .02f);
    face(-x, y, -z, x, y, -z, x, y, z, -x, y, z, edge);      /* top */
    face(-x, -y, z, x, -y, z, x, -y, -z, -x, -y, -z, edge);  /* bottom */
    u32 tint = shade(0xffffffff, light);
    u32 glow = (tint & 0xffffff00) | 0x58, none = tint & 0xffffff00;
    if (front) GX_LoadTexObj(front, GX_TEXMAP0);
    float s0 = front ? 0 : .02f, s1 = front ? 1 : .02f;
    u32 top = front ? tint : shade(blank, light), low = front ? tint : shade(blank, .82f * light);
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v3(-x, y, z, top, s0, s0);
    v3(x, y, z, top, s1, s0);
    v3(x, -y, z, low, s1, s1);
    v3(-x, -y, z, low, s0, s1);
    GX_End();
    /* Reflection: the lower 40% mirrored under the box, fading out. */
    if (!front) glow = (low & 0xffffff00) | 0x40, none = low & 0xffffff00;
    GX_Begin(GX_QUADS, GX_VTXFMT1, 4);
    v3(-x, -y - 3, z, glow, s0, s1);
    v3(x, -y - 3, z, glow, s1, s1);
    v3(x, -y - 3 - r, z, none, s1, front ? .78f : s1);
    v3(-x, -y - 3 - r, z, none, s0, front ? .78f : s1);
    GX_End();
    if (front) GX_LoadTexObj(&font, GX_TEXMAP0);
}

/* A disc in the box plane, slid out by `out` and spinning by `turn` degrees. */
void scene_disc(float sx, float sy, float dz, float yaw, float out, float turn, float radius)
{
    place(sx, sy, dz, yaw);
    Mtx m, r, t;
    guMtxRotDeg(r, 'y', yaw);
    guMtxTrans(m, sx - 320, 240 - sy, dz - SCENE_D);
    guMtxConcat(m, r, m);
    guMtxTrans(t, out, 0, 0);
    guMtxConcat(m, t, m);
    guMtxRotDeg(r, 'z', turn);
    guMtxConcat(m, r, m);
    GX_LoadPosMtxImm(m, GX_PNMTX1);
    static const u32 ring[] = {0xd9e2eaff, 0xf6f9fcff, 0xc5d1dcff, 0xeef3f8ff};
    for (int band = 0; band < 3; band++) {
        float r0 = radius * (band == 0 ? 1 : band == 1 ? .72f : .36f);
        float r1 = radius * (band == 0 ? .72f : band == 1 ? .36f : .12f);
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, 2 * 33);
        for (int i = 0; i <= 32; i++) {
            float a = i * 6.2831853f / 32, c = cosf(a), s = sinf(a);
            u32 col = band == 1 ? 0x2f86d6ff : ring[(i / 4 + band) & 3];
            v3(c * r0, s * r0, 0, col, .02f, .02f);
            v3(c * r1, s * r1, 0, band == 1 ? 0x56a8eeff : ring[(i / 4 + band + 1) & 3], .02f, .02f);
        }
        GX_End();
    }
}
