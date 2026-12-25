#ifndef WS_STATS_H
#define WS_STATS_H
#include <stdint.h>
#include <stdbool.h>

/* Ratings and play history, kept in apps/wii-store/played.txt on SD (or USB). */
typedef struct {
    char id[7];
    char title[65];
    char platform[9]; /* "wii" / "gamecube" */
    int rating;       /* 0 = not rated, 1-5 */
    unsigned sessions;
    uint64_t seconds, last;
} ws_stat_t;

/* Loads the file and adds the length of the last Wii game session (play_rec.dat). */
void stats_init(void);
ws_stat_t *stats_get(const char *id); /* NULL if never played or rated */
void stats_started(const char *id, const char *title, const char *platform);
void stats_rate(const char *id, const char *title, const char *platform, int stars);
/* "Played 3 times / 2 h 5 min / last 22 Dec 2026" */
void stats_summary(const ws_stat_t *s, char *out, int n);
/* Sends everything to the paired computer so its shop can suggest games. */
void stats_sync(const char *server);
/* The game played most recently, for "Continue playing"; NULL if none. */
ws_stat_t *stats_latest(void);
#endif
