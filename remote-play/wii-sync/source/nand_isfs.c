/*
 * NAND backend for saves.h, through ISFS.
 *
 * Write safety:
 *  - the current folder is copied to the SD/USB drive first; no copy, no write;
 *  - a file whose size does not change (the usual case) is overwritten in
 *    place, so it keeps its owner and permissions;
 *  - other files are built in /tmp with the right owner before anything is
 *    touched; if that fails, the save is left as it was.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <gccore.h>
#include "saves.h"
#include "sha1.h"

#define NAME_LEN  13
#define MAX_SAVE  (32u << 20)
#define ALIGN32(n) (((n) + 31) & ~31u)

static const char *TYPES[] = {"00010000", "00010001", "00010004"};
static char nand_backups[128];

void nand_set_backup_dir(const char *dir)
{
    snprintf(nand_backups, sizeof(nand_backups), "%s", dir);
}

/* names are NUL separated; returns the count, <0 if not a folder */
static int list_dir(const char *path, char **names)
{
    static u32 num ATTRIBUTE_ALIGN(32);
    *names = NULL;
    if (ISFS_ReadDir(path, NULL, &num) < 0) return -1;
    if (!num) return 0;
    *names = memalign(32, ALIGN32(num * NAME_LEN));
    if (!*names || ISFS_ReadDir(path, *names, &num) < 0) {
        free(*names);
        *names = NULL;
        return -1;
    }
    return num;
}

static int read_path(const char *path, uint8_t **buf, uint32_t *size)
{
    static fstats st ATTRIBUTE_ALIGN(32);
    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd < 0) return -1;
    int rc = -1;
    *buf = NULL;
    if (ISFS_GetFileStats(fd, &st) >= 0 && st.file_length <= MAX_SAVE) {
        *size = st.file_length;
        *buf = memalign(32, ALIGN32(*size) + 32);
        if (*buf && (!*size || ISFS_Read(fd, *buf, *size) == (s32)*size)) rc = 0;
    }
    ISFS_Close(fd);
    if (rc) { free(*buf); *buf = NULL; }
    return rc;
}

/* walks data/, adding every file to t */
static int walk(const char *base, const char *rel, wrp_title_t *t, int depth)
{
    char path[96], *names;
    snprintf(path, sizeof(path), "%s%s%s", base, *rel ? "/" : "", rel);
    int n = list_dir(path, &names);
    if (n < 0) return -1;
    int rc = 0;
    const char *name = names;
    for (int i = 0; i < n && !rc; i++, name += strlen(name) + 1) {
        char child[64], full[128], *sub;
        snprintf(child, sizeof(child), "%s%s%s", rel, *rel ? "/" : "", name);
        if (!valid_path(child)) { rc = -1; break; }      /* skip the whole title */
        snprintf(full, sizeof(full), "%s/%s", base, child);
        if (list_dir(full, &sub) >= 0) {
            free(sub);
            rc = depth < 3 ? walk(base, child, t, depth + 1) : -1;
            continue;
        }
        uint8_t *buf;
        uint32_t size;
        char sha[41];
        if (read_path(full, &buf, &size)) { rc = -1; break; }
        sha1_hex(buf, size, sha);
        free(buf);
        rc = title_add(t, child, size, sha);
    }
    free(names);
    return rc;
}

static void data_dir(const char *tid, char *out, size_t len)
{
    snprintf(out, len, "/title/%s/data", tid);
}

int nand_scan(wrp_list_t *out)
{
    int readable = 0;
    for (int h = 0; h < 3; h++) {
        char path[64], *names;
        snprintf(path, sizeof(path), "/title/%s", TYPES[h]);
        int n = list_dir(path, &names);
        if (n < 0) continue;
        readable = 1;
        const char *lo = names;
        for (int i = 0; i < n; i++, lo += strlen(lo) + 1) {
            char tid[20], data[64];
            snprintf(tid, sizeof(tid), "%s/%s", TYPES[h], lo);
            if (!valid_tid(tid) || !strcmp(tid, "00010001/4c554c5a") ||
                !strcmp(tid, "00010001/48415858"))        /* Homebrew Channel */
                continue;
            data_dir(tid, data, sizeof(data));
            wrp_title_t *t = list_add(out, tid);
            if (!t) break;
            if (walk(data, "", t, 0) || !t->nfiles) {     /* unreadable or empty */
                free(t->files);
                out->count--;
            }
        }
        free(names);
    }
    return readable ? 0 : -1;
}

bool nand_has_title(const char *tid)
{
    char path[64], *names;
    data_dir(tid, path, sizeof(path));
    int n = list_dir(path, &names);
    free(names);
    return n >= 0;
}

int nand_read(const char *tid, const char *path, uint8_t **buf, uint32_t *size)
{
    char full[128];
    if (!valid_tid(tid) || !valid_path(path)) return -1;
    snprintf(full, sizeof(full), "/title/%s/data/%s", tid, path);
    return read_path(full, buf, size);
}

static void mkdirs(const char *path)          /* "usb:/a/b/c" */
{
    char p[256];
    snprintf(p, sizeof(p), "%s", path);
    for (char *s = strchr(p, '/'); s; s = strchr(s + 1, '/')) {
        if (s[-1] == ':') continue;
        *s = '\0';
        mkdir(p, 0777);
        *s = '/';
    }
    mkdir(p, 0777);
}

static int backup(const char *tid, const wrp_title_t *old)
{
    if (!*nand_backups) return -1;
    char root[200], flat[24];
    snprintf(flat, sizeof(flat), "%s", tid);
    for (char *c = flat; *c; c++)
        if (*c == '/') *c = '-';
    snprintf(root, sizeof(root), "%s/%s-%lld", nand_backups, flat, (long long)time(NULL));
    mkdirs(root);
    for (int i = 0; i < old->nfiles; i++) {
        uint8_t *buf;
        uint32_t size;
        char dest[288];
        if (nand_read(tid, old->files[i].path, &buf, &size)) return -1;
        snprintf(dest, sizeof(dest), "%s/%s", root, old->files[i].path);
        char *slash = strrchr(dest, '/');
        *slash = '\0';
        mkdirs(dest);
        *slash = '/';
        FILE *f = fopen(dest, "wb");
        int ok = f && fwrite(buf, 1, size, f) == size;
        if (f && fclose(f)) ok = 0;
        free(buf);
        if (!ok) return -1;
    }
    return 0;
}

static int write_fd(const char *path, const uint8_t *data, uint32_t size)
{
    /* ISFS needs 32-byte aligned buffers */
    uint8_t *buf = memalign(32, ALIGN32(size) + 32);
    if (!buf) return -1;
    memcpy(buf, data, size);
    s32 fd = ISFS_Open(path, ISFS_OPEN_WRITE);
    int rc = -1;
    if (fd >= 0) {
        rc = !size || ISFS_Write(fd, buf, size) == (s32)size ? 0 : -1;
        if (ISFS_Close(fd) < 0) rc = -1;
    }
    free(buf);
    return rc;
}

typedef struct {
    u32 owner;
    u16 group;
    u8  attr, o, g, x;
} attr_t;

static int get_attr(const char *path, attr_t *a)
{
    static u32 owner ATTRIBUTE_ALIGN(32);
    static u16 group ATTRIBUTE_ALIGN(32);
    static u8 attr ATTRIBUTE_ALIGN(32), o ATTRIBUTE_ALIGN(32), g ATTRIBUTE_ALIGN(32),
              x ATTRIBUTE_ALIGN(32);
    if (ISFS_GetAttr(path, &owner, &group, &attr, &o, &g, &x) < 0) return -1;
    *a = (attr_t){owner, group, attr, o, g, x};
    return 0;
}

static const wrp_file_t *find(const wrp_title_t *t, const char *path)
{
    for (int i = 0; i < t->nfiles; i++)
        if (!strcmp(t->files[i].path, path)) return &t->files[i];
    return NULL;
}

static void tmp_paths(int i, const char *path, char *dir, char *file, size_t len)
{
    const char *base = strrchr(path, '/');
    snprintf(dir, len, "/tmp/wrp%d", i);
    snprintf(file, len, "%s/%s", dir, base ? base + 1 : path);
}

int nand_write_title(const wrp_title_t *t, uint8_t *const *bufs)
{
    char data[64], dest[128], dir[64], tmp[96];
    data_dir(t->tid, data, sizeof(data));

    wrp_list_t cur = {0};
    wrp_title_t *old = list_add(&cur, t->tid);
    int rc = -1;
    char *staged = calloc(t->nfiles, 1);
    if (!old || !staged || walk(data, "", old, 0) || backup(t->tid, old)) goto end;

    attr_t model;
    if (old->nfiles) {
        snprintf(dest, sizeof(dest), "%s/%s", data, old->files[0].path);
        if (get_attr(dest, &model)) goto end;
    } else {
        if (get_attr(data, &model)) goto end;
        model.o = model.g = ISFS_OPEN_RW;
        model.x = 0;
    }

    /* 1. stage everything that cannot be overwritten in place */
    for (int i = 0; i < t->nfiles; i++) {
        const wrp_file_t *o = find(old, t->files[i].path);
        if (o && o->size == t->files[i].size) continue;
        if (strchr(t->files[i].path, '/') && !o) goto end;   /* new subfolders: not yet */
        attr_t a = model;
        if (o) {
            snprintf(dest, sizeof(dest), "%s/%s", data, o->path);
            if (get_attr(dest, &a)) goto end;
        }
        tmp_paths(i, t->files[i].path, dir, tmp, sizeof(tmp));
        ISFS_Delete(tmp);
        ISFS_CreateDir(dir, 0, ISFS_OPEN_RW, ISFS_OPEN_RW, ISFS_OPEN_RW);
        if (ISFS_CreateFile(tmp, a.attr, a.o, a.g, a.x) < 0) goto end;
        staged[i] = 1;
        if (write_fd(tmp, bufs[i], t->files[i].size)) goto end;
        if (ISFS_SetAttr(tmp, a.owner, a.group, a.attr, a.o, a.g, a.x) < 0) {
            attr_t now;      /* fine if the owner is already right */
            if (get_attr(tmp, &now) || now.owner != a.owner || now.group != a.group) goto end;
        }
    }

    /* 2. commit */
    rc = 0;
    for (int i = 0; i < t->nfiles; i++) {
        const wrp_file_t *o = find(old, t->files[i].path);
        snprintf(dest, sizeof(dest), "%s/%s", data, t->files[i].path);
        if (staged[i]) {
            tmp_paths(i, t->files[i].path, dir, tmp, sizeof(tmp));
            if (o) ISFS_Delete(dest);
            if (ISFS_Rename(tmp, dest) < 0) rc = -1;
        } else if (strcmp(o->sha1, t->files[i].sha1) && write_fd(dest, bufs[i], o->size)) {
            rc = -1;
        }
    }
    for (int i = 0; i < old->nfiles; i++)
        if (!find(t, old->files[i].path)) {
            snprintf(dest, sizeof(dest), "%s/%s", data, old->files[i].path);
            ISFS_Delete(dest);
        }
end:
    for (int i = 0; staged && i < t->nfiles; i++) {
        tmp_paths(i, t->files[i].path, dir, tmp, sizeof(tmp));
        ISFS_Delete(tmp);
        ISFS_Delete(dir);
    }
    free(staged);
    list_free(&cur);
    return rc;
}
