#include "pick.h"
#include <string.h>
#include <strings.h>

static unsigned be32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

int pick_is_remote(const unsigned char *n)
{
    unsigned sum = 0;
    for (int i = 4; i < NBI_SIZE; i += 4) sum += be32(n + i);
    if (sum != be32(n) || n[0x0B] != 8) return 0;

    /* argsoff and the argv offsets count from 0x1000 = start of argbuf (0x20) */
    unsigned off = be32(n + 4);
    if (off < 0x1000 || off > 0x1FF8 || off & 3) return 0;
    if (be32(n + 0x20 + off - 0x1000) < 1) return 0;
    unsigned arg = be32(n + 0x20 + off - 0x1000 + 4);
    if (arg < 0x1000 || arg + sizeof(CHANNEL_ID) > 0x2000) return 0;
    const char *s = (const char *)n + 0x20 + arg - 0x1000;
    return !strncasecmp(s, CHANNEL_ID, sizeof(CHANNEL_ID));
}
