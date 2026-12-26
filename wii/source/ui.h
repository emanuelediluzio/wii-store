#ifndef WS_UI_H
#define WS_UI_H

#include <stdbool.h>
#include <stdint.h>
#include "catalog.h"
#include "config.h"
#include "storage.h"
void ui_friends(const ws_config_t *,const ws_storage_t *);
#include "homebrew.h"
#include "stats.h"
#include "storage.h"

typedef enum {
    BTN_NONE, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,
    BTN_A, BTN_B, BTN_HOME, BTN_PLUS, BTN_MINUS, BTN_1, BTN_2
} ws_button_t;

bool ui_space(const ws_storage_t *,uint64_t,uint64_t,uint64_t);
void        ui_init(void);
ws_button_t ui_wait_button(void);       /* blocks until a button is pressed */
ws_button_t ui_poll_button(void);       /* non-blocking */
void        ui_message(const char *fmt, ...);

/* Simple D-pad text input for search queries. Returns true if confirmed. */
bool ui_input_text(const char *prompt, char *buf, int max_len);

/* Returns chosen device index, or -1 if cancelled. */
int  ui_select_device(ws_storage_t devs[DEV_COUNT]);

/* Returns 0 = Games, 1 = Queue, 2 = Homebrew, 3 = Installed, -1/-2 = back/exit. */
int  ui_select_mode(const ws_storage_t *dev, bool desktop);

/* Installed drive manager: returns index, or -2 = back, -1 = exit. */
int  ui_installed_list(const ws_installed_t *items, int count, int selected,
                       const ws_storage_t *dev);
/* Returns: 0 = back, 1 = fetch cover, 2 = fetch cheats, 3 = delete, 4 = backup, 5 = restore. */
bool ui_controller(const ws_storage_t *dev, const ws_installed_t *item);
int  ui_installed_detail(const ws_installed_t *item, bool desktop);

/* Games browser:
 *   >= 0: selected game index
 *   -2:   change device/mode
 *   -3:   search requested
 *   -4:   previous category (legacy homebrew)
 *   -5:   next category
 *   -1:   HOME / exit
 */
int  ui_game_list(const ws_catalog_t *cat, int selected,
                  const ws_storage_t *dev, const char *query, const char *cat_filter, const char *preview);
bool ui_game_detail(const ws_game_t *g, const ws_storage_t *dev, bool installed, const char *preview);

/* Homebrew browser (same negative return codes as ui_game_list). */
int  ui_hb_list(const ws_hb_catalog_t *cat, int selected,
                const ws_storage_t *dev, const char *query, const char *cat_filter,const char *server);
bool ui_hb_detail(const ws_homebrew_t *hb, const ws_storage_t *dev,const char *server);

/* Progress callback for http_download (B = cancel). */
int  ui_progress(uint64_t done, uint64_t total, void *user);

int ui_online_list(const ws_hb_catalog_t *rows, int sel, const ws_storage_t *dev, int page,
                   const char *server, const ws_filters_t *filters);
bool ui_online_confirm(const ws_homebrew_t *game, const ws_storage_t *dev, const char *server);
bool ui_filters(ws_filters_t *filters, const ws_storage_t *dev);
void ui_splash(const char *status, int start, int end);
/* Games Shop home. Returns an index into mine, 1000 + index into hb->apps, -1 back,
   -2 all games, -3 search. row_io/col_io keep the selection between calls. */
int ui_games_shop(const ws_installed_t *mine, int nmine, const ws_hb_catalog_t *hb,
                  const int *const rows[2], const int nrow[2], const ws_storage_t *dev,
                  int *row_io, int *col_io);
/* Games Shop: your disc and drive games as covers. Returns an index, -1 back. */
int ui_games_grid(const ws_installed_t *mine, int n, const ws_storage_t *dev, int *sel_io);
/* One frame of the animated loading screen; t counts frames. */
void ui_loading(const char *section, const char *status, int t);
bool confirm_remove_copy(const ws_installed_t *item);

int ui_disc_detail(const ws_installed_t *item); /* 1 play, 2 GX, 0 back */
/* Game page with rating and history: 6 play, 10 more options, 11 mods, 0 back. */
int ui_game_page(const ws_installed_t *item, bool disc);
/* A short list of choices: index, or below 0 for back. */
int ui_choose(const char *title, const char **labels, int count, int selected);
int ui_select_offline(const ws_storage_t *dev, const char **labels, int count);
/* Announces a started game in the current Friends room (or the computer's room). */
void ui_friends_announce(const ws_config_t *cfg, const char *title);
/* What the home screen shows about friends, filled by ui_friends_status. */
typedef struct {
    bool ok, taken;       /* ok: the service answered; taken: our nickname belongs to someone else */
    int online, unread, invites, nfriends;
    char code[20];
    char line[120];       /* "Luigi is playing Mario Kart Wii" */
    char last[150];       /* newest unread message, "Luigi: see you online" */
} ws_friends_status_t;
/* Loads the profile; false when no nickname was chosen yet. */
bool ui_profile_ready(const ws_config_t *cfg);
/* Asks the friends service for the home summary (blocking, safe in a worker thread). */
int ui_friends_status(ws_friends_status_t *st);
/* Profile page: picture, nickname, about me and friend code. setup: first time, nickname required. */
bool ui_profile(const ws_storage_t *dev, bool setup);

typedef struct {
    const ws_stat_t *last;     /* Continue playing, or NULL */
    bool profile;              /* a nickname exists */
    /* Swapped by the background thread; NULL until the first reply. */
    const ws_friends_status_t *volatile friends;
    volatile char update[24];                     /* newer version available, or "" */
} ws_home_t;
/* Home: 0..count-1 a section, 10 continue playing, 11 friends, 12 update, 13 profile,
   -1 HOME (exit), -2 B (storage). */
int ui_home(const ws_storage_t *dev, const char **labels, int count, const ws_home_t *home, int *sel_io);
#endif
