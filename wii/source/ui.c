#include <stdio.h>
#include <stdarg.h>
#include <stdbool.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "ui.h"

#define PAGE 18   /* righe di lista visibili nella console */

static void *xfb;
static GXRModeObj *rmode;

static void cls(void) { printf("\x1b[2J\x1b[2;0H"); }

void ui_init(void)
{
    VIDEO_Init();
    WPAD_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
                 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
}

static ws_button_t map(u32 d)
{
    if (d & WPAD_BUTTON_UP)    return BTN_UP;
    if (d & WPAD_BUTTON_DOWN)  return BTN_DOWN;
    if (d & WPAD_BUTTON_LEFT)  return BTN_LEFT;
    if (d & WPAD_BUTTON_RIGHT) return BTN_RIGHT;
    if (d & WPAD_BUTTON_A)     return BTN_A;
    if (d & WPAD_BUTTON_B)     return BTN_B;
    if (d & WPAD_BUTTON_HOME)  return BTN_HOME;
    if (d & WPAD_BUTTON_PLUS)  return BTN_PLUS;
    if (d & WPAD_BUTTON_MINUS) return BTN_MINUS;
    /* TODO: Classic Controller e controller GameCube (PAD_ButtonsDown) */
    return BTN_NONE;
}

ws_button_t ui_poll_button(void)
{
    WPAD_ScanPads();
    return map(WPAD_ButtonsDown(0));
}

ws_button_t ui_wait_button(void)
{
    ws_button_t b;
    while ((b = ui_poll_button()) == BTN_NONE) VIDEO_WaitVSync();
    return b;
}

void ui_message(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

static void gib(uint64_t b, char *out, int n)
{
    snprintf(out, n, "%.2f GiB", (double)b / (1ULL << 30));
}

int ui_select_device(ws_storage_t devs[DEV_COUNT])
{
    int sel = 0;
    for (;;) {
        cls();
        printf("wii-store  -  scegli la periferica\n\n");
        for (int i = 0; i < DEV_COUNT; i++) {
            char fr[24] = "-";
            if (devs[i].mounted) gib(devs[i].free_bytes, fr, sizeof(fr));
            printf(" %c %-4s %s  libero: %s\n", i == sel ? '>' : ' ',
                   devs[i].name, devs[i].mounted ? "ok      " : "assente ", fr);
        }
        printf("\n A = scegli   HOME = esci\n");
        switch (ui_wait_button()) {
        case BTN_UP:   sel = (sel + DEV_COUNT - 1) % DEV_COUNT; break;
        case BTN_DOWN: sel = (sel + 1) % DEV_COUNT; break;
        case BTN_A:    if (devs[sel].mounted) return sel; break;
        case BTN_HOME: case BTN_B: return -1;
        default: break;
        }
    }
}

int ui_game_list(const ws_catalog_t *cat, int sel, const ws_storage_t *dev)
{
    if (cat->count == 0) {
        cls();
        printf("La libreria è vuota (o il server non risponde).\n\nB = indietro\n");
        ui_wait_button();
        return -1;
    }
    for (;;) {
        cls();
        printf("wii-store  -  libreria (%d giochi)  ->  %s\n\n", cat->count, dev->name);
        int top = sel - sel % PAGE;
        for (int i = top; i < cat->count && i < top + PAGE; i++) {
            const ws_game_t *g = &cat->games[i];
            printf(" %c %s  %-40.40s %s\n", i == sel ? '>' : ' ',
                   g->id, g->title, storage_game_installed(dev, g->id) ? "[installato]" : "");
        }
        printf("\n A = dettagli   B = cambia periferica   +/- = pagina   HOME = esci\n");
        switch (ui_wait_button()) {
        case BTN_UP:    if (sel > 0) sel--; break;
        case BTN_DOWN:  if (sel < cat->count - 1) sel++; break;
        case BTN_PLUS:  sel = sel + PAGE < cat->count ? sel + PAGE : cat->count - 1; break;
        case BTN_MINUS: sel = sel - PAGE > 0 ? sel - PAGE : 0; break;
        case BTN_A:     return sel;
        case BTN_B:     return -2;   /* torna alla scelta periferica */
        case BTN_HOME:  return -1;
        default: break;
        }
    }
}

bool ui_game_detail(const ws_game_t *g, const ws_storage_t *dev, bool installed)
{
    char sz[24], fr[24];
    gib(g->size, sz, sizeof(sz));
    gib(dev->free_bytes, fr, sizeof(fr));
    cls();
    printf("%s\n\n", g->title);
    printf(" ID:          %s\n", g->id);
    printf(" Piattaforma: %s   Regione: %s\n", g->platform, g->region);
    printf(" Dimensione:  %s   Libero su %s: %s\n", sz, dev->name, fr);
    printf(" Stato:       %s\n\n", installed ? "già installato" : "non installato");
    /* TODO: copertina, descrizione (da GameTDB, via server di casa). */
    printf(" A = %s   B = indietro\n", installed ? "reinstalla" : "installa");
    for (;;) {
        ws_button_t b = ui_wait_button();
        if (b == BTN_A) return true;
        if (b == BTN_B || b == BTN_HOME) return false;
    }
}

int ui_progress(uint64_t done, uint64_t total, void *user)
{
    (void)user;
    static int last = -1;
    int pct = total ? (int)(done * 100 / total) : 0;
    if (pct != last) {
        last = pct;
        printf("\r Download: %3d%%  (%llu / %llu MiB)   B = annulla ",
               pct, (unsigned long long)(done >> 20), (unsigned long long)(total >> 20));
        fflush(stdout);
    }
    return ui_poll_button() == BTN_B;   /* != 0 annulla */
}
