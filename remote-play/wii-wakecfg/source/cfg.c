/* Pure buffer logic, also compiled on the host by the tests. */
#include <stdio.h>
#include <string.h>
#include "cfg.h"

#define OFF_URLS     0x9C
#define URL_LEN      0x80
#define OFF_WAKEUP   0x3F8
#define OFF_CHECKSUM 0x3FC

static unsigned get32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static unsigned checksum(const unsigned char *cfg)
{
    unsigned sum = 0;
    for (int i = 0; i < OFF_CHECKSUM; i += 4) sum += get32(cfg + i);
    return sum;
}

int cfg_valid(const unsigned char *cfg)
{
    return !memcmp(cfg, "WcCf", 4) && get32(cfg + OFF_CHECKSUM) == checksum(cfg);
}

int cfg_apply(unsigned char *cfg, const char *base)
{
    static const char *pages[] = {"check.cgi", "receive.cgi", "delete.cgi"}; /* slots 1..3 */
    if (!cfg_valid(cfg)) return -1;
    for (int i = 0; i < 3; i++) {
        char url[URL_LEN];
        int n = snprintf(url, sizeof(url), "%s/cgi-bin/%s", base, pages[i]);
        if (n < 0 || n >= URL_LEN) return -1;
        unsigned char *slot = cfg + OFF_URLS + (i + 1) * URL_LEN;
        memset(slot, 0, URL_LEN);
        memcpy(slot, url, n);
    }
    put32(cfg + OFF_WAKEUP, 1);
    put32(cfg + OFF_CHECKSUM, checksum(cfg));
    return 0;
}
