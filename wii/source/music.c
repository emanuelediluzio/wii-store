#include "music.h"
#include <asndlib.h>
#include <gccore.h>
#include <math.h>

// "Tide Pool" – original eight-bar loop. Render once, then let the DSP play it
// independently of blocking SD, USB and network operations.
enum { RATE = 16000, STEP = 5000, LENGTH = 64 * STEP };
static s16 pcm[LENGTH] ATTRIBUTE_ALIGN(32);
static float sine[1024];
static bool enabled;

static void note(int at, int midi, int steps, float gain)
{
    u32 phase = 0, inc = 4294967296.0 * 440 * exp2f((midi - 69) / 12.f) / RATE;
    int length = steps * STEP;
    for (int i = 0; i < length; i++, phase += inc) {
        float t = (float)i / length, env = (1 - t) * (1 - t) * fminf(1, i / 220.f);
        float sound = sine[phase >> 22] + .24f * env * sine[(phase * 2) >> 22];
        pcm[(at * STEP + i) % LENGTH] += gain * sound * env;
    }
}

void music_start(void)
{
    static const int chords[][4] = {{41, 57, 60, 64}, {40, 55, 59, 62}, {38, 53, 57, 60},
                                    {43, 55, 60, 65}, {41, 57, 60, 67}, {45, 55, 60, 64},
                                    {38, 53, 57, 64}, {43, 53, 59, 62}};
    static const int bells[][2] = {{2, 76},  {5, 79},  {7, 81},  {11, 74}, {17, 72}, {20, 76},
                                   {26, 74}, {29, 67}, {34, 79}, {37, 84}, {39, 81}, {43, 76},
                                   {49, 77}, {52, 76}, {55, 72}, {59, 74}};
    for (int i = 0; i < 1024; i++)
        sine[i] = sinf(i * 6.2831853f / 1024);
    for (int i = 0; i < 8; i++) {
        note(8 * i, chords[i][0], 9, 3900);
        for (int j = 1; j <= 3; j++)
            note(8 * i + j - 1, chords[i][j], 10, 1650);
        note(8 * i + 5, chords[i][0] + 12, 3, 1550);
    }
    for (unsigned i = 0; i < sizeof bells / sizeof *bells; i++) {
        note(bells[i][0], bells[i][1], 6, 3100);
        note(bells[i][0] + 3, bells[i][1], 5, 700);
    }
    DCFlushRange(pcm, sizeof pcm);
    ASND_Init();
    enabled = ASND_SetInfiniteVoice(0, VOICE_MONO_16BIT, RATE, 0, pcm, sizeof pcm, 100, 100) == 0;
    ASND_Pause(0);
}
bool music_enabled(void) { return enabled; }
bool music_toggle(void)
{
    enabled = !enabled;
    ASND_Pause(!enabled);
    return enabled;
}
void music_stop(void) { ASND_End(); }
