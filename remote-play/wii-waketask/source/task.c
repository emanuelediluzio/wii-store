#include "task.h"
#include <string.h>

#define SLOTS 120
#define FIRST 8 /* 0-7 are reserved for the system */

unsigned dl_be32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
static void w16(unsigned char *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static void w32(unsigned char *p, unsigned v) { w16(p, v >> 16); w16(p + 2, v); }

int dl_valid(const unsigned char *d)
{
    if (memcmp(d, "WcDl", 4) || dl_be32(d + 4) != 1 || d[0x14] || d[0x15] != SLOTS) return 0;
    for (int i = 0; i < SLOTS; i++)
        if (DL_ENTRY(d, i)[0] || DL_ENTRY(d, i)[1] != i) return 0;
    return 1;
}

int task_find(const unsigned char *d, const char *url)
{
    for (int i = FIRST; i < SLOTS; i++) {
        const unsigned char *e = DL_ENTRY(d, i);
        if (e[2] == 2 && dl_be32(e + 8) == TASK_ID && !strncmp((const char *)e + 0xB4, url, 0xEC)) return i;
    }
    return -1;
}

static void clear(unsigned char *d, int i)
{
    memset(DL_RECORD(d, i), 0, 16);
    memset(DL_ENTRY(d, i), 0, 512);
    w16(DL_ENTRY(d, i), i);
    DL_ENTRY(d, i)[2] = 0xFF;
}

int task_add(unsigned char *d, const char *url, int minutes)
{
    if (strlen(url) >= 0xEC) return -1;
    int slot = task_find(d, url);
    unsigned last = 1;
    for (int i = 0; i < SLOTS; i++) {
        const unsigned char *e = DL_ENTRY(d, i);
        if (e[2] == 0xFF) {
            if (slot < 0 && i >= FIRST && !dl_be32(DL_RECORD(d, i))) slot = i;
        } else if (dl_be32(e + 0x30) > last) {
            last = dl_be32(e + 0x30);
        }
    }
    if (slot < 0) return -1;
    clear(d, slot);

    unsigned char *r = DL_RECORD(d, slot), *e = DL_ENTRY(d, slot);
    w32(r, TASK_ID);
    /* Due at once: a time already past. Zero is said to be never run. */
    w32(r + 4, last);
    r[12] = 0xC0;

    e[2] = 2;                    /* message board mail */
    e[3] = 0xC0;
    w32(e + 4, 1 << 2);          /* plain content, no RSA signature */
    w32(e + 8, TASK_ID);
    w32(e + 0xC, 0x00010008);
    w32(e + 0x10, TASK_ID);
    w16(e + 0x14, 0x4842);
    w16(e + 0x18, 0x7FFF);       /* downloads left */
    w16(e + 0x1C, minutes);
    w16(e + 0x1E, 5);            /* minutes to wait after an error */
    strcpy((char *)e + 0xB4, url);
    return slot;
}

int task_remove(unsigned char *d, const char *url)
{
    int slot = task_find(d, url);
    if (slot >= 0) clear(d, slot);
    return slot;
}
