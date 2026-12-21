#include "music.h"
#include <asndlib.h>
#include <gccore.h>
#include <stdint.h>

// 16 kHz mono, signed big-endian samples. Keep the loop in the executable
// so playback never competes with the installer for SD/USB access.
__asm__(".pushsection .rodata\n.balign 32\n.global music_pcm\nmusic_pcm:\n.incbin "
        "\"../assets/menu.pcm\"\n.global music_end\nmusic_end:\n.popsection");
extern unsigned char music_pcm[], music_end[];
static bool enabled, ready;

void music_start(void)
{
    size_t bytes = (uintptr_t)music_end - (uintptr_t)music_pcm;
    DCFlushRange(music_pcm, bytes);
    ASND_Init();
    ready = ASND_SetInfiniteVoice(0, VOICE_MONO_16BIT, 16000, 0, music_pcm, bytes, 85, 85) == 0;
    enabled = ready;
    ASND_Pause(!enabled);
}
bool music_enabled(void) { return enabled; }
bool music_toggle(void)
{
    enabled = ready && !enabled;
    ASND_Pause(!enabled);
    return enabled;
}
void music_stop(void) { ASND_End(); }
