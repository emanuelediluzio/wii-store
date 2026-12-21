#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "play.h"

static const char *gx_root(void)
{
    return access("sd:/apps/usbloader_gx/boot.dol", F_OK)==0?"sd:/apps/usbloader_gx":"usb:/apps/usbloader_gx";
}

const char *open_gx(const ws_storage_t *dev)
{
    ws_installed_t gx={0};
    strcpy(gx.platform,"app");
    strcpy(gx.name,"usbloader_gx");
    strcpy(gx.path,gx_root());
    return play_installed(&gx,dev);
}

void gx_profile(const char *id,char *out,int n)
{
    const char *names[]={"Off","No SSL","Wiimmfi","AltWFC","Custom"};
    char path[128],line[256];
    int mode=-1;
    snprintf(path,sizeof path,"%s/GXGlobal.cfg",gx_root());
    FILE *f=fopen(path,"r");
    if(f){
        while(fgets(line,sizeof line,f))if(sscanf(line," PrivateServer = %d",&mode)==1)break;
        fclose(f);
    }
    snprintf(path,sizeof path,"%s/GXGameSettings.cfg",gx_root());
    f=fopen(path,"r");
    char *buf=malloc(20480);
    bool override=false;
    if(f && buf)while(fgets(buf,20480,f)){
        if(strncmp(buf,"game:",5)||strncasecmp(buf+5,id,6)||buf[11]!=' ')continue;
        char *p=strstr(buf,"PrivateServer:");
        int v;
        if(p&&sscanf(p,"PrivateServer:%d",&v)==1&&v>=0){mode=v;override=true;}
        break;
    }
    if(f)fclose(f);
    free(buf);
    snprintf(out,n,"GX %s server  /  %s",override?"game":"global",mode>=0&&mode<5?names[mode]:"Check settings");
}
