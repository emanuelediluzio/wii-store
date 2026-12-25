/*
 * The same in-memory FS permission patch save managers use (the pattern is
 * the one from libruntimeiospatch). UNTESTED ON HARDWARE.
 */
#include <string.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include "perms.h"

#define HW_AHBPROT 0xCD800064
#define MEM_PROT   0xCD8B420A

int perms_unlock_nand(void)
{
    static const u8 old[] = {0x42, 0x8B, 0xD0, 0x01, 0x25, 0x66};
    static const u8 new[] = {0x42, 0x8B, 0xE0, 0x01, 0x25, 0x66};

    if (read32(HW_AHBPROT) != 0xFFFFFFFF) return 0;
    u32 start = *(vu32 *)0x80003134;               /* start of IOS memory */
    if (start < 0x90000000 || start >= 0x94000000) return 0;

    write16(MEM_PROT, 0);
    int patched = 0;
    for (u8 *p = (u8 *)start; p < (u8 *)0x94000000 - sizeof(old); p++) {
        if (!memcmp(p, old, sizeof(old))) {
            memcpy(p, new, sizeof(new));
            DCFlushRange((u8 *)((u32)p & ~31), 64);
            ICInvalidateRange((u8 *)((u32)p & ~31), 64);
            patched = 1;
        }
    }
    return patched;
}
