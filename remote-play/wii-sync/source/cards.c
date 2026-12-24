/*
 * Nintendont keeps one raw memory card per game in <drive>/saves/<ID4>.raw.
 * Plain files, so this module is portable and tested on the host.
 */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "saves.h"
#include "sha1.h"

#define MAX_ROOTS 2
#define MAX_CARD  (16u << 20)

static char roots[MAX_ROOTS][192];
static int  nroots;
static char backups[224];

void cards_set_roots(const char *const *r, int n, const char *backup_dir)
{
    nroots = n > MAX_ROOTS ? MAX_ROOTS : n;
    for (int i = 0; i < nroots; i++)
        snprintf(roots[i], sizeof(roots[i]), "%s", r[i]);
    snprintf(backups, sizeof(backups), "%s", backup_dir);
}

static int read_file(const char *path, uint8_t **buf, uint32_t *size)
{
    struct stat st;
    if (stat(path, &st) || st.st_size <= 0 || st.st_size > MAX_CARD) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    *buf = malloc(st.st_size);
    *size = st.st_size;
    int rc = *buf && fread(*buf, 1, *size, f) == *size ? 0 : -1;
    fclose(f);
    if (rc) { free(*buf); *buf = NULL; }
    return rc;
}

static int write_file(const char *path, const uint8_t *buf, uint32_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int rc = fwrite(buf, 1, size, f) == size ? 0 : -1;
    if (fclose(f)) rc = -1;
    return rc;
}

static bool tid_to_id4(const char *tid, char id4[5])
{
    if (!valid_tid(tid) || strncmp(tid, "gc/", 3)) return false;
    for (int i = 0; i < 4; i++) {
        unsigned v;
        if (sscanf(tid + 3 + 2 * i, "%2x", &v) != 1 || !(isupper((int)v) || isdigit((int)v)))
            return false;
        id4[i] = (char)v;
    }
    id4[4] = '\0';
    return true;
}

static bool card_path(const char *tid, char *out, size_t len)
{
    char id4[5];
    if (!tid_to_id4(tid, id4)) return false;
    for (int i = 0; i < nroots; i++) {
        struct stat st;
        snprintf(out, len, "%ssaves/%s.raw", roots[i], id4);
        if (!stat(out, &st)) return true;
    }
    return false;
}

/* A drive that already holds GameCube games or cards. */
static const char *gc_root(void)
{
    static const char *dirs[] = {"saves", "games"};
    for (int d = 0; d < 2; d++)
        for (int i = 0; i < nroots; i++) {
            char p[256];
            struct stat st;
            snprintf(p, sizeof(p), "%s%s", roots[i], dirs[d]);
            if (!stat(p, &st) && S_ISDIR(st.st_mode)) return roots[i];
        }
    return NULL;
}

bool cards_available(const char *tid)
{
    char p[256];
    return card_path(tid, p, sizeof(p)) || gc_root() != NULL;
}

int cards_scan(wrp_list_t *out)
{
    for (int i = 0; i < nroots; i++) {
        char dir[256];
        snprintf(dir, sizeof(dir), "%ssaves", roots[i]);
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            const char *n = e->d_name;
            if (strlen(n) != 8 || strcasecmp(n + 4, ".raw")) continue;
            char tid[20];
            snprintf(tid, sizeof(tid), "gc/%02x%02x%02x%02x", (unsigned char)n[0],
                     (unsigned char)n[1], (unsigned char)n[2], (unsigned char)n[3]);
            char id4[5];
            bool seen = !tid_to_id4(tid, id4);
            for (int k = 0; k < out->count; k++)
                if (!strcmp(out->items[k].tid, tid)) seen = true;
            if (seen) continue;
            uint8_t *buf;
            uint32_t size;
            if (cards_read(tid, &buf, &size)) continue;
            char sha[41];
            sha1_hex(buf, size, sha);
            free(buf);
            wrp_title_t *t = list_add(out, tid);
            if (t) title_add(t, "card.raw", size, sha);
        }
        closedir(d);
    }
    return 0;
}

int cards_read(const char *tid, uint8_t **buf, uint32_t *size)
{
    char p[256];
    if (!card_path(tid, p, sizeof(p))) return -1;
    return read_file(p, buf, size);
}

int cards_write(const char *tid, const uint8_t *buf, uint32_t size)
{
    char path[256], tmp[272], id4[5];
    if (!tid_to_id4(tid, id4) || size > MAX_CARD) return -1;
    if (!card_path(tid, path, sizeof(path))) {
        const char *root = gc_root();
        if (!root) return -1;
        snprintf(path, sizeof(path), "%ssaves", root);
        mkdir(path, 0777);
        snprintf(path, sizeof(path), "%ssaves/%s.raw", root, id4);
    } else {
        /* keep the card we are about to replace */
        uint8_t *old;
        uint32_t old_size;
        char keep[320];
        if (read_file(path, &old, &old_size)) return -1;
        mkdir(backups, 0777);
        snprintf(keep, sizeof(keep), "%s/%s-%lld.raw", backups, id4, (long long)time(NULL));
        int rc = write_file(keep, old, old_size);
        free(old);
        if (rc) return -1;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (write_file(tmp, buf, size)) { unlink(tmp); return -1; }
    unlink(path);              /* FAT rename cannot overwrite */
    return rename(tmp, path);
}

char *games_json(void)
{
    static const char *dirs[] = {"wbfs", "games"};
    size_t cap = 4096, len = 1;
    char *out = malloc(cap);
    if (!out) return NULL;
    strcpy(out, "[");
    for (int i = 0; i < nroots; i++)
        for (int d = 0; d < 2; d++) {
            char path[256];
            snprintf(path, sizeof(path), "%s%s", roots[i], dirs[d]);
            DIR *dir = opendir(path);
            if (!dir) continue;
            struct dirent *e;
            while ((e = readdir(dir))) {
                /* "<Title> [ID6]" */
                const char *open = strrchr(e->d_name, '[');
                if (!open || strlen(open) != 8 || open[7] != ']') continue;
                char id[7], title[96];
                memcpy(id, open + 1, 6);
                id[6] = '\0';
                if (strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != 6) continue;
                int t = 0;
                for (const char *c = e->d_name; c < open && t < 94; c++)
                    if ((unsigned char)*c >= 0x20 && *c != '"' && *c != '\\') title[t++] = *c;
                while (t && title[t - 1] == ' ') t--;
                title[t] = '\0';
                if (len + 256 > cap) {
                    char *n = realloc(out, cap *= 2);
                    if (!n) break;
                    out = n;
                }
                len += snprintf(out + len, cap - len, "%s{\"id\":\"%s\",\"title\":\"%s\",\"platform\":\"%s\"}",
                                len > 1 ? "," : "", id, title, d ? "gamecube" : "wii");
            }
            closedir(dir);
        }
    strcpy(out + len, "]");
    return out;
}
