#ifndef WRP_SAVES_H
#define WRP_SAVES_H

#include <stdbool.h>
#include <stdint.h>

/*
 * A "title" is one save set: either a NAND title's data folder
 * ("00010000/524d4350") or a Nintendont memory card ("gc/524d4345",
 * one file called "card.raw").
 */

typedef struct {
    char     path[64];      /* relative to data/, e.g. "save1.dat" */
    uint32_t size;
    char     sha1[41];
} wrp_file_t;

typedef struct {
    char        tid[20];
    int         nfiles, cap;
    wrp_file_t *files;
} wrp_title_t;

typedef struct {
    wrp_title_t *items;
    int          count, cap;
} wrp_list_t;

/* --- portable helpers (saves.c) --- */
wrp_title_t *list_add(wrp_list_t *l, const char *tid);
int          title_add(wrp_title_t *t, const char *path, uint32_t size, const char *sha1);
void         list_free(wrp_list_t *l);
bool         valid_tid(const char *tid);
bool         valid_path(const char *path);    /* NAND-safe, no "..", names <= 12 */

/* --- NAND backend (nand_isfs.c on the Wii, a fake one in the host test) ---
 * Buffers returned by *_read are malloc'd and owned by the caller. */
int  nand_scan(wrp_list_t *out);
bool nand_has_title(const char *tid);
int  nand_read(const char *tid, const char *path, uint8_t **buf, uint32_t *size);
/* Backs up the current folder, then replaces it. 0 on success; on failure
 * nothing is changed unless the message says otherwise. */
int  nand_write_title(const wrp_title_t *t, uint8_t *const *bufs);

/* --- GameCube memory cards (cards.c, plain files) --- */
void cards_set_roots(const char *const *roots, int n, const char *backup_dir);
int  cards_scan(wrp_list_t *out);
bool cards_available(const char *tid);
int  cards_read(const char *tid, uint8_t **buf, uint32_t *size);
int  cards_write(const char *tid, const uint8_t *buf, uint32_t size);
/* JSON array of the games installed on the drives. */
char *games_json(void);

#endif
