/* Starts the installed wii-sync channel, to test it without menus or a wake.
 * Send it with: python3 tools/wiiload.py <wii-ip> launch.dol */
#include <gccore.h>
#include <ogc/wiilaunch.h>
#include <stdio.h>
#include <unistd.h>

#define CHANNEL_TITLE 0x0001000857525053ULL /* see tools/make_channel.py */

int main(void)
{
    VIDEO_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(fb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    printf("\n\nStarting the wii-sync channel...\n");
    s32 init = WII_Initialize();
    s32 ret = init < 0 ? init : WII_LaunchTitle(CHANNEL_TITLE);

    /* Only reached when the launch failed. */
    printf("Could not start it (error %d). Back in 20 s.\n", (int)ret);
    sleep(20);
    return 0;
}
