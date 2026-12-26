// Compile with -DWS_HOST_TEST and run from a fresh temporary working directory. No Wii SDK required.
#include "play.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
const char *play_installed(const ws_installed_t *game, const ws_storage_t *dev){return NULL;}
int main(void){
    assert(!mkdir("sd:",0700));
    assert(!mkdir("sd:/apps",0700));
    assert(!mkdir("sd:/apps/usbloader_gx",0700));
    assert(!gx_set_server("RMCE01",2));
    fclose(fopen("sd:/apps/usbloader_gx/boot.dol","wb"));
    const char *path="sd:/apps/usbloader_gx/GXGameSettings.cfg";
    FILE *f=fopen(path,"wb");
    fputs("# USB Loader GX R1283\ngame:RMCE01 = VideoMode:3; PrivateServer:0; Language:2;\ngame:OTHER1 = PrivateServer:4;\n",f);
    fclose(f);
    assert(gx_set_server("RMCE01",2));
    char text[1024]={0};
    f=fopen(path,"rb");assert(fread(text,1,1023,f)>0);fclose(f);
    assert(strstr(text,"VideoMode:3; PrivateServer:2; Language:2;"));
    assert(strstr(text,"game:OTHER1 = PrivateServer:4;"));
    gx_profile("RMCE01",text,sizeof text);
    assert(strstr(text,"Wiimmfi"));
    assert(gx_set_server("RMCE01",-1));
    gx_profile("RMCE01",text,sizeof text);
    assert(!strstr(text,"Wiimmfi"));
    assert(gx_set_server("RMCP01",2));
    gx_profile("RMCP01",text,sizeof text);
    assert(strstr(text,"Wiimmfi"));
    assert(!gx_set_server("...",2));
}
