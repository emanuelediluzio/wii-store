#include "music.h"
#include <asndlib.h>
#include <gccore.h>
#include <stdint.h>
#include <math.h>

// 16 kHz mono, signed big-endian samples. Keep the loop in the executable
// so playback never competes with the installer for SD/USB access.
__asm__(".pushsection .rodata\n.balign 32\n.global music_pcm\nmusic_pcm:\n.incbin "
        "\"../assets/menu.pcm\"\n.global music_end\nmusic_end:\n.popsection");
extern unsigned char music_pcm[], music_end[];
static bool enabled, ready;

// Short, softly enveloped tones on their own DSP voice.
static s16 effects[3][1792] ATTRIBUTE_ALIGN(32);
static unsigned last_tick;
extern unsigned ticks;
void ui_sound(int sound)
{
    if (!ready || (sound == SOUND_FOCUS && ticks - last_tick < 4))
        return;
    last_tick = ticks;
    ASND_StopVoice(1);
    ASND_SetVoice(1, VOICE_MONO_16BIT, 16000, 0, effects[sound], sizeof effects[0], 110, 110, NULL);
}

void music_start(void)
{
    size_t bytes = (uintptr_t)music_end - (uintptr_t)music_pcm;
    DCFlushRange(music_pcm, bytes);
    for (int k = 0; k < 3; k++) {
        int n = k ? 1792 : 704;
        float phase = 0;
        for (int i = 0; i < n; i++) {
            float t = (float)i / n;
            float hz = k == 0 ? 1050 - 310 * t : k == 1 ? 620 + 400 * t : 600 - 325 * t;
            phase += 6.2831853f * hz / 16000.f;
            effects[k][i] = (k ? 12500 : 7200) * sinf(phase) * fminf(1, t * 20) * (1 - t) * (1 - t);
        }
    }
    DCFlushRange(effects, sizeof effects);
    ASND_Init();
    ready = ASND_SetInfiniteVoice(0, VOICE_MONO_16BIT, 16000, 0, music_pcm, bytes, 85, 85) == 0;
    enabled = ready;
    ASND_Pause(0);
}
bool music_enabled(void) { return enabled; }
bool music_toggle(void)
{
    enabled = ready && !enabled;
    ASND_PauseVoice(0, !enabled);
    return enabled;
}
void music_stop(void) { ASND_End(); }
