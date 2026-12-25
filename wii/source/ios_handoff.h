#pragma once
/* Fresh IOS for the next program, keeping hardware access (AHBPROT). Shared with channel/forwarder.
   A plain IOS_ReloadIOS drops the access granted by the Homebrew Channel's <ahb_access/> or by the
   channel's TMD, and the next program then starts without it. As USB Loader GX does before each
   reload, make ES grant it again: patch the access check in the running IOS, then reload. */
#include <gccore.h>
#include <string.h>
#include <ogc/machine/processor.h>

static inline bool ahb_open(void) { return read32(0x0d800064) == 0xffffffff; }

static inline void ios_handoff(void)
{
    static const u8 check[] = {0x68, 0x5b, 0x22, 0xec, 0x00, 0x52, 0x18, 0x9b,
                               0x68, 0x1b, 0x46, 0x98, 0x07, 0xdb};
    if (ahb_open()) {
        write16(0x0d8b420a, 0);   /* MEM2 protection off; the reload turns it on again */
        /* IOS sits between the address stored at 0x80003134 and the end of MEM2. */
        u8 *p = *(u8 **)0x80003134, *end = (u8 *)0x94000000 - 32;
        if (p >= (u8 *)0x90000000 && p < end)
            for (; p < end; p++)
                if (*p == check[0] && !memcmp(p, check, sizeof check)) {
                    p[25] = 1;
                    DCFlushRange((void *)((uintptr_t)(p + 25) & ~(uintptr_t)31), 32);
                }
    }
    IOS_ReloadIOS(IOS_GetVersion());
}
