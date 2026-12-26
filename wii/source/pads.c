#include "pads.h"
#include "play.h"
#include <gccore.h>
#include <malloc.h>
#include <ogc/es.h>
#include <ogc/isfs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* SHA-1 of the FAKEMOTE.app built by .github/workflows/controllers.yml: a cIOS lists the hash
   of each of its modules, so the one with the pads can be recognised without any setting. */
static const u8 module_hash[][20] = {
#include "pads_hash.h"
};

static bool has_module(u32 slot)
{
    u64 title = 0x0000000100000000ULL | slot;
    u32 size = 0;
    if (ES_GetStoredTMDSize(title, &size) < 0 || !size || size > MAX_SIGNED_TMD_SIZE) return false;
    signed_blob *blob = memalign(32, (size + 31) & ~31);
    if (!blob) return false;
    bool found = false;
    if (ES_GetStoredTMD(title, blob, size) >= 0) {
        const tmd *t = SIGNATURE_PAYLOAD(blob);
        for (int i = 0; i < t->num_contents && !found; i++)
            for (unsigned h = 0; h < sizeof module_hash / sizeof *module_hash; h++)
                if (!memcmp(t->contents[i].hash, module_hash[h], 20)) found = true;
    }
    free(blob);
    return found;
}

int pads_slot(void)
{
    static int slot = -1;
    if (slot >= 0) return slot;
    slot = 0;
    /* 200 is left out: that one belongs to Nintendont and only works with it. */
    for (int s = 255; s > 200 && !slot; s--)
        if (has_module(s)) slot = s;
    return slot;
}

/* apps/wii-store/pads.txt: game, mode, then what USB Loader GX had before (ios, autoios). */
typedef struct { char id[7]; int mode, ios, autoios; } choice_t;

static void file_path(const ws_storage_t *dev, char *out, int n)
{
    snprintf(out, n, "%sapps/wii-store/pads.txt", dev->root);
}

static bool find(const ws_storage_t *dev, const char *id, choice_t *out)
{
    char path[96], line[64];
    file_path(dev, path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool found = false;
    while (!found && fgets(line, sizeof line, f)) {
        choice_t c;
        if (sscanf(line, "%6s %d %d %d", c.id, &c.mode, &c.ios, &c.autoios) == 4 &&
            !strcmp(c.id, id) && c.mode > PAD_NORMAL && c.mode < PAD_MODES) {
            *out = c;
            found = true;
        }
    }
    fclose(f);
    return found;
}

static bool store(const ws_storage_t *dev, const choice_t *c)
{
    char path[96], tmp[104], line[64];
    file_path(dev, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *in = fopen(path, "r"), *out = fopen(tmp, "w");
    if (!out) {
        if (in) fclose(in);
        return false;
    }
    while (in && fgets(line, sizeof line, in))
        if (strncmp(line, c->id, 6)) fputs(line, out);
    if (in) fclose(in);
    if (c->mode != PAD_NORMAL)
        fprintf(out, "%s %d %d %d\n", c->id, c->mode, c->ios, c->autoios);
    bool ok = !ferror(out);
    if (fclose(out) || !ok) {
        remove(tmp);
        return false;
    }
    remove(path);
    return !rename(tmp, path);
}

int pads_choice(const ws_storage_t *dev, const char *id)
{
    choice_t c;
    return find(dev, id, &c) ? c.mode : PAD_NORMAL;
}

bool pads_choose(const ws_storage_t *dev, const char *id, int mode)
{
    if (mode < PAD_NORMAL || mode >= PAD_MODES || strlen(id) != 6) return false;
    choice_t c = {.ios = -1, .autoios = -1};
    bool had = find(dev, id, &c);
    if (mode == PAD_NORMAL) {
        if (!had) return true;
        if (!gx_set_ios(id, c.ios, c.autoios)) return false;
    } else {
        if (!pads_slot()) return false;
        /* Remember what the game used before, once, to put it back later. */
        if (!had) gx_get_ios(id, &c.ios, &c.autoios);
    }
    strcpy(c.id, id);
    c.mode = mode;
    if (mode != PAD_NORMAL && !store(dev, &c)) return false;
    if (mode == PAD_NORMAL) return store(dev, &c);
    return gx_set_ios(id, pads_slot(), 1); /* 1: the slot below, not GX's own pick */
}

/* fakemote's launch hint (include/input_device.h there): which controller the pad starts as.
   It names the game, so one left behind does nothing to any other title. */
void pads_before_launch(const ws_storage_t *dev, const char *id)
{
    static const char path[] ATTRIBUTE_ALIGN(32) = "/shared2/sys/ds4wiibt.hnt";
    static u8 hint[32] ATTRIBUTE_ALIGN(32);
    int mode = pads_choice(dev, id);
    if (mode == PAD_NORMAL) return;
    memset(hint, 0, sizeof hint);
    memcpy(hint, "FMHT\1", 5);
    hint[5] = mode; /* HINT_START_WIIMOTE, _NUNCHUK, _CLASSIC: same numbers */
    hint[6] = 0;    /* held upright or sideways: from what the game asks for */
    memcpy(hint + 12, id, 4);
    if (ISFS_Initialize() < 0) return;
    ISFS_Delete(path);
    if (ISFS_CreateFile(path, 0, ISFS_OPEN_RW, ISFS_OPEN_RW, ISFS_OPEN_RW) >= 0) {
        s32 fd = ISFS_Open(path, ISFS_OPEN_WRITE);
        if (fd >= 0) {
            ISFS_Write(fd, hint, 16);
            ISFS_Close(fd);
        }
    }
    ISFS_Deinitialize();
}

const char *pads_pair(const ws_storage_t *dev)
{
    char path[64];
    snprintf(path, sizeof path, "%sapps/ds4pair_wii/boot.dol", dev->root);
    if (access(path, F_OK)) return "The pairing tool is missing.\nCopy apps/ds4pair_wii to the drive.";
    return play_restart(path);
}
